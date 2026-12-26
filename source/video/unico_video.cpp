#include "unico_video.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace zp {

bool UnicoVideo::init() {
    m_topTarget    = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    m_bottomTarget = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    if (!m_topTarget || !m_bottomTarget) {
        shutdown();
        return false;
    }

    // Offscreen RenderTarget 512x256 en VRAM para componer 384x224 a 1:1 sin costuras entre tiles
    if (!C3D_TexInitVRAM(&m_arcadeTex, 512, 256, GPU_RGBA8)) {
        shutdown();
        return false;
    }
    m_arcadeTexInit = true;
    C3D_TexSetWrap(&m_arcadeTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);

    m_arcadeTarget = C3D_RenderTargetCreateFromTex(&m_arcadeTex, GPU_TEXFACE_2D, 0, -1);
    if (!m_arcadeTarget) {
        shutdown();
        return false;
    }

    // Región activa 384x224 dentro de 512x256: con Mtx_Ortho(0, 512, 256, 0),
    // scene_y=0 queda en v=1.0 y scene_y=224 en v=1.0 - 224/256 (sin invertir pos.h).
    m_arcadeSubtex.width  = kArcadeWidth;
    m_arcadeSubtex.height = kArcadeHeight;
    m_arcadeSubtex.left   = 0.0f;
    m_arcadeSubtex.right  = static_cast<float>(kArcadeWidth) / 512.0f;
    m_arcadeSubtex.top    = 1.0f;
    m_arcadeSubtex.bottom = 1.0f - (static_cast<float>(kArcadeHeight) / 256.0f);

    if (!m_tileCache.init()) {
        shutdown();
        return false;
    }

    m_uiSheet = C2D_SpriteSheetLoad("romfs:/gfx/ui_hud.t3x");
    if (!m_uiSheet) {
        shutdown();
        return false;
    }

    m_textBuf = C2D_TextBufNew(512);
    if (!m_textBuf) {
        shutdown();
        return false;
    }

    std::memset(m_vram, 0, sizeof(m_vram));
    std::memset(m_scroll, 0, sizeof(m_scroll));
    std::memset(m_spriteram, 0, sizeof(m_spriteram));
    std::memset(m_palram, 0, sizeof(m_palram));
    m_backdropColor = C2D_Color32(10, 14, 28, 255);

    return true;
}

void UnicoVideo::shutdown() {
    if (m_textBuf) {
        C2D_TextBufDelete(m_textBuf);
        m_textBuf = nullptr;
    }
    if (m_uiSheet) {
        C2D_SpriteSheetFree(m_uiSheet);
        m_uiSheet = nullptr;
    }
    m_tileCache.shutdown();

    if (m_arcadeTarget) {
        C3D_RenderTargetDelete(m_arcadeTarget);
        m_arcadeTarget = nullptr;
    }
    if (m_arcadeTexInit) {
        C3D_TexDelete(&m_arcadeTex);
        m_arcadeTexInit = false;
    }
    if (m_bottomTarget) {
        C3D_RenderTargetDelete(m_bottomTarget);
        m_bottomTarget = nullptr;
    }
    if (m_topTarget) {
        C3D_RenderTargetDelete(m_topTarget);
        m_topTarget = nullptr;
    }
}

void UnicoVideo::writeVram16(uint32_t wordOffset, uint16_t data, uint16_t memMask) {
    if (wordOffset < kVramWords) {
        m_vram[wordOffset] = static_cast<uint16_t>((m_vram[wordOffset] & ~memMask) | (data & memMask));
    }
}

void UnicoVideo::writeScroll16(uint32_t wordOffset, uint16_t data, uint16_t memMask) {
    if (wordOffset < kScrollWords) {
        m_scroll[wordOffset] = static_cast<uint16_t>((m_scroll[wordOffset] & ~memMask) | (data & memMask));
    }
}

void UnicoVideo::writeSpriteRam16(uint32_t wordOffset, uint16_t data, uint16_t memMask) {
    if (wordOffset < kSpriteRamWords) {
        m_spriteram[wordOffset] = static_cast<uint16_t>((m_spriteram[wordOffset] & ~memMask) | (data & memMask));
    }
}

void UnicoVideo::writePalette16(uint32_t wordOffset, uint16_t data, uint16_t memMask) {
    if (wordOffset >= kPalRamWords) {
        return;
    }
    m_palram[wordOffset] = static_cast<uint16_t>((m_palram[wordOffset] & ~memMask) | (data & memMask));

    // unico_R6G6B6X: 4 bytes por entrada (2 words): byte 0 = R6, byte 1 = G6, byte 2 = B6, byte 3 = X
    const uint32_t colorIdx = wordOffset >> 1U; // 0..8191
    const uint32_t raw = (static_cast<uint32_t>(m_palram[colorIdx * 2U + 0U]) << 16U) |
                          static_cast<uint32_t>(m_palram[colorIdx * 2U + 1U]);

    const uint8_t r6 = static_cast<uint8_t>((raw >> 24U) & 0xFCU);
    const uint8_t g6 = static_cast<uint8_t>((raw >> 16U) & 0xFCU);
    const uint8_t b6 = static_cast<uint8_t>((raw >>  8U) & 0xFCU);

    const uint8_t r8 = static_cast<uint8_t>(r6 | (r6 >> 6U));
    const uint8_t g8 = static_cast<uint8_t>(g6 | (g6 >> 6U));
    const uint8_t b8 = static_cast<uint8_t>(b6 | (b6 >> 6U));

    const uint32_t palId = colorIdx >> 8U;
    const uint32_t pen   = colorIdx & 0xFFU;
    m_tileCache.setPaletteColor(palId, pen, r8, g8, b8);

    // En unico.cpp: bitmap.fill(0x1f00, cliprect) -> primer pen de la última paleta (paleta 31, pen 0)
    if (colorIdx == 0x1F00U) {
        m_backdropColor = C2D_Color32(r8, g8, b8, 255);
    }
}

void UnicoVideo::drawTilemapLayer(int layerIdx) {
    // Mapeo exacto de unico.cpp (video_start + screen_update):
    //   Layer 0 -> vram + 0x8000 bytes (word 0x4000), scrolldx = -0x32, scrolldy = -0x0f, sx = scroll[0], sy = scroll[1]
    //   Layer 1 -> vram + 0x0000 bytes (word 0x0000), scrolldx = -0x30, scrolldy = -0x0f, sx = scroll[5], sy = scroll[10]
    //   Layer 2 -> vram + 0x4000 bytes (word 0x2000), scrolldx = -0x2e, scrolldy = -0x0f, sx = scroll[4], sy = scroll[2]
    uint32_t vramBaseWord = 0;
    int scrolldx = 0;
    int scrolldy = -0x0F;
    int rawSx = 0;
    int rawSy = 0;

    if (layerIdx == 0) {
        vramBaseWord = 0x4000U;
        scrolldx     = -0x32;
        rawSx        = static_cast<int16_t>(m_scroll[0x00]);
        rawSy        = static_cast<int16_t>(m_scroll[0x01]);
    } else if (layerIdx == 1) {
        vramBaseWord = 0x0000U;
        scrolldx     = -0x30;
        rawSx        = static_cast<int16_t>(m_scroll[0x05]);
        rawSy        = static_cast<int16_t>(m_scroll[0x0A]);
    } else {
        vramBaseWord = 0x2000U;
        scrolldx     = -0x2E;
        rawSx        = static_cast<int16_t>(m_scroll[0x04]);
        rawSy        = static_cast<int16_t>(m_scroll[0x02]);
    }

    // MAME tilemap: screen_pos = tilemap_pos - scrollx + scrolldx (mod 1024 px, 64x64 tiles de 16x16)
    const int effScrollX = (rawSx - scrolldx) & 0x3FF;
    const int effScrollY = (rawSy - scrolldy) & 0x3FF;

    const int firstTileX = effScrollX >> 4;
    const int firstTileY = effScrollY >> 4;
    const int subX       = effScrollX & 15;
    const int subY       = effScrollY & 15;

    const int cols = (kArcadeWidth / 16) + (subX ? 1 : 0);
    const int rows = (kArcadeHeight / 16) + (subY ? 1 : 0);
    const uint16_t* layerVram = &m_vram[vramBaseWord];

    for (int ry = 0; ry < rows; ++ry) {
        const int ty = (firstTileY + ry) & 63;
        const float drawY = static_cast<float>(ry * 16 - subY);
        const uint32_t rowBase = static_cast<uint32_t>(ty) * 64U;

        for (int rx = 0; rx < cols; ++rx) {
            const int tx = (firstTileX + rx) & 63;
            const uint32_t tileIdx = rowBase + static_cast<uint32_t>(tx);
            const uint16_t code = layerVram[tileIdx * 2U + 0U] & 0x7FFFU;
            if (m_tileCache.isTileEmpty(TileDomain::Tilemap, code)) {
                continue;
            }

            const uint16_t attr  = layerVram[tileIdx * 2U + 1U];
            const uint8_t  pal   = static_cast<uint8_t>(attr & 0x1FU);
            const float    flipX = (attr & 0x20U) ? -1.0f : 1.0f;
            const float    flipY = (attr & 0x40U) ? -1.0f : 1.0f;
            const float    drawX = static_cast<float>(rx * 16 - subX);

            C2D_Image img = m_tileCache.getTileImage(TileDomain::Tilemap, code, pal);
            C2D_DrawImageAt(img, drawX, drawY, 0.0f, nullptr, flipX, flipY);
        }
    }
}

void UnicoVideo::drawSpritesByPriority(int targetPriority) {
    // En unico.cpp, pdrawgfx recorre offs de mayor a menor bloqueando píxeles previos,
    // por lo que los índices más altos en spriteram están AL FRENTE.
    // Con orden de pintor back-to-front por prioridad, recorremos de 0 a 255 para que los mayores queden arriba.
    constexpr int kSpritesScrollDx = -0x3F;
    constexpr int kSpritesScrollDy = -0x0E;

    for (uint32_t offs = 0; offs < kSpriteRamWords; offs += 4U) {
        const uint16_t attr = m_spriteram[offs + 3U];
        const int priority  = (attr >> 12U) & 0x3;
        if (priority != targetPriority) {
            continue;
        }

        int sx = static_cast<int>(m_spriteram[offs + 0U]) + kSpritesScrollDx;
        int sy = static_cast<int>(m_spriteram[offs + 1U]) + kSpritesScrollDy;
        sx = (sx & 0x1FF) - (sx & 0x200);
        sy = (sy & 0x1FF) - (sy & 0x200);

        if (sy <= -16 || sy >= kArcadeHeight) {
            continue;
        }

        uint16_t    code  = m_spriteram[offs + 2U];
        const int   dimX  = ((attr >> 8U) & 0xF) + 1;
        const bool  flipX = (attr & 0x020U) != 0;
        const bool  flipY = (attr & 0x040U) != 0;
        const uint8_t pal = static_cast<uint8_t>(attr & 0x1FU);

        int startX, endX, incX;
        if (flipX) {
            startX = sx + (dimX - 1) * 16;
            endX   = sx - 16;
            incX   = -16;
        } else {
            startX = sx;
            endX   = sx + dimX * 16;
            incX   = +16;
        }

        const float scaleX = flipX ? -1.0f : 1.0f;
        const float scaleY = flipY ? -1.0f : 1.0f;
        const float drawY  = static_cast<float>(sy);

        for (int x = startX; x != endX; x += incX, ++code) {
            if (x <= -16 || x >= kArcadeWidth) {
                continue;
            }
            const uint16_t c = code & 0x7FFFU;
            if (m_tileCache.isTileEmpty(TileDomain::Sprite, c)) {
                continue;
            }
            C2D_Image img = m_tileCache.getTileImage(TileDomain::Sprite, c, pal);
            C2D_DrawImageAt(img, static_cast<float>(x), drawY, 0.0f, nullptr, scaleX, scaleY);
        }
    }
}

void UnicoVideo::composeArcadeOffscreen() {
    m_tileCache.resetFrameStats();

    C2D_TargetClear(m_arcadeTarget, m_backdropColor);
    C2D_SceneBegin(m_arcadeTarget);

    // Orden real de máscaras en unico.cpp (draw_sprites + screen_update):
    //   L0 = 1<<1 (0x02), L1 = 1<<2 (0x04), L2 = 1<<4 (0x10)
    //   pri 0 (0xFE) -> detrás de L0
    //   pri 2 (0xFC) -> sobre L0, detrás de L1 y L2
    //   pri 1 (0xF0) -> sobre L0 y L1, detrás de L2
    //   pri 3 (0x00) -> sobre todas las capas
    drawSpritesByPriority(0);
    drawTilemapLayer(0);
    drawSpritesByPriority(2);
    drawTilemapLayer(1);
    drawSpritesByPriority(1);
    drawTilemapLayer(2);
    drawSpritesByPriority(3);

    // Asegurar flush selectivo de cualquier tile coloreado antes de que el GPU procese la cola
    m_tileCache.flushDirty();
    C2D_Flush();
}

void UnicoVideo::drawArcadeTexture(float dstX, float dstY, float dstW, float dstH, bool linearFilter) {
    const GPU_TEXTURE_FILTER_PARAM flt = linearFilter ? GPU_LINEAR : GPU_NEAREST;
    C3D_TexSetFilter(&m_arcadeTex, flt, flt);

    C2D_Image arcadeImg{ &m_arcadeTex, &m_arcadeSubtex };
    C2D_DrawParams params{};
    params.pos.x    = dstX;
    params.pos.y    = dstY;
    params.pos.w    = dstW;
    params.pos.h    = dstH;
    params.center.x = 0.0f;
    params.center.y = 0.0f;
    params.depth    = 0.0f;
    params.angle    = 0.0f;
    C2D_DrawImage(arcadeImg, &params, nullptr);
}

void UnicoVideo::renderTopHud(const Lightgun3DS& gun, float fpsEstimate,
                              bool audioActive, bool hiscoreReady) {
    // Panel superior informativo en Modo 1 (Táctil Directo)
    C2D_DrawRectSolid(10.0f, 10.0f, 0.0f, 380.0f, 220.0f, C2D_Color32(12, 18, 34, 255));
    C2D_DrawRectSolid(12.0f, 12.0f, 0.0f, 376.0f, 34.0f, C2D_Color32(22, 42, 78, 255));

    C2D_TextBufClear(m_textBuf);
    auto drawLine = [&](const char* str, float x, float y, float scale, uint32_t col) {
        C2D_Text txt{};
        C2D_TextParse(&txt, m_textBuf, str);
        C2D_TextOptimize(&txt);
        C2D_DrawText(&txt, C2D_WithColor, x, y, 0.0f, scale, scale, col);
    };

    drawLine("ZERO POINT (1998, UNICO) - 3DS PORT 1:1", 22.0f, 19.0f, 0.54f, C2D_Color32(255, 225, 60, 255));

    char buf1[96];
    const char* aspectStr = (gun.aspect() == BottomAspect::Full320x240)
                                ? "320x240 Completo"
                                : "320x187 Letterbox (12:7)";
    std::snprintf(buf1, sizeof(buf1), "MODO 1: Tactil Directo (%s)", aspectStr);
    drawLine(buf1, 22.0f, 54.0f, 0.49f, C2D_Color32(0, 235, 255, 255));

    char buf2[96];
    std::snprintf(
        buf2, sizeof(buf2),
        "FPS: %5.1f  |  Mira: X=%3d Y=%3d  |  Tiles/f: %lu",
        fpsEstimate, gun.gunX(), gun.gunY(),
        static_cast<unsigned long>(m_tileCache.frameUploads())
    );
    drawLine(buf2, 22.0f, 79.0f, 0.45f, C2D_Color32(235, 240, 255, 255));

    char buf3[96];
    std::snprintf(
        buf3, sizeof(buf3),
        "Audio: %s  |  HighScores SD: %s",
        audioActive ? "ndsp (OKI+OPL2)" : "Silencio (sin DSP)",
        hiscoreReady ? "Guardado" : "Activo"
    );
    drawLine(buf3, 22.0f, 102.0f, 0.44f, C2D_Color32(150, 235, 170, 255));

    drawLine("Controles Arcade:", 22.0f, 134.0f, 0.47f, C2D_Color32(255, 200, 90, 255));
    drawLine("• Y: Insert Coin   |   START: 1P Start", 26.0f, 154.0f, 0.44f, C2D_Color32(225, 235, 250, 255));
    drawLine("• Tocar pantalla inferior (o L/R/A): Disparar", 26.0f, 173.0f, 0.43f, C2D_Color32(215, 225, 240, 255));
    drawLine("• SELECT: Modo Pixel-Perfect (384x224 arriba) | X: Aspecto", 26.0f, 192.0f, 0.42f, C2D_Color32(215, 225, 240, 255));
    drawLine("• START + SELECT (mantener): Guardar y salir", 26.0f, 210.0f, 0.41f, C2D_Color32(160, 175, 200, 255));
}

void UnicoVideo::renderBottomTouchpad(const Lightgun3DS& gun) {
    // Touchpad táctico absoluto en Modo 2 (Pixel-Perfect)
    C2D_DrawRectSolid(4.0f, 4.0f, 0.0f, 312.0f, 232.0f, C2D_Color32(10, 18, 32, 255));
    const uint32_t gridCol = C2D_Color32(24, 54, 88, 255);

    for (int gx = 32; gx < 320; gx += 32) {
        C2D_DrawLine(static_cast<float>(gx), 6.0f, gridCol, static_cast<float>(gx), 234.0f, gridCol, 1.0f, 0.0f);
    }
    for (int gy = 30; gy < 240; gy += 30) {
        C2D_DrawLine(6.0f, static_cast<float>(gy), gridCol, 314.0f, static_cast<float>(gy), gridCol, 1.0f, 0.0f);
    }

    // Posición proporcional equivalente en el touchpad 320x240
    const float padX = (static_cast<float>(gun.gunX()) * 320.0f) / static_cast<float>(kArcadeWidth);
    const float padY = (static_cast<float>(gun.gunY()) * 240.0f) / static_cast<float>(kArcadeHeight);
    const uint32_t guideCol = gun.triggerActive()
                                  ? C2D_Color32(255, 200, 40, 200)
                                  : C2D_Color32(0, 220, 255, 130);
    C2D_DrawLine(padX, 6.0f, guideCol, padX, 234.0f, guideCol, 1.0f, 0.0f);
    C2D_DrawLine(6.0f, padY, guideCol, 314.0f, padY, guideCol, 1.0f, 0.0f);

    if (m_uiSheet && C2D_SpriteSheetCount(m_uiSheet) >= 3) {
        C2D_Image dot = C2D_SpriteSheetGetImage(m_uiSheet, 2);
        C2D_DrawImageAt(dot, padX - 8.0f, padY - 8.0f, 0.0f, nullptr, 1.0f, 1.0f);
    }

    C2D_TextBufClear(m_textBuf);
    auto drawLine = [&](const char* str, float x, float y, float scale, uint32_t col) {
        C2D_Text txt{};
        C2D_TextParse(&txt, m_textBuf, str);
        C2D_TextOptimize(&txt);
        C2D_DrawText(&txt, C2D_WithColor, x, y, 0.0f, scale, scale, col);
    };

    drawLine("TOUCHPAD ABSOLUTO 1:1 (MODO PIXEL-PERFECT)", 14.0f, 10.0f, 0.43f, C2D_Color32(0, 235, 255, 255));
    drawLine("Desliza stylus para apuntar | L / R / A / B: Disparar | SELECT: Modo 1", 14.0f, 218.0f, 0.39f, C2D_Color32(215, 225, 240, 255));
}

void UnicoVideo::renderFrame(const Lightgun3DS& gun, uint32_t frameCount, float fpsEstimate,
                             bool audioActive, bool hiscoreReady) {
    (void)frameCount;
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);

    // 1) Composición arcade 384x224 en RenderTarget offscreen (GPU)
    composeArcadeOffscreen();

    if (gun.mode() == DisplayMode::TouchDirect) {
        // 2a) Modo 1 (Táctil Directo): Juego en pantalla inferior + HUD en pantalla superior
        C2D_TargetClear(m_topTarget, C2D_Color32(4, 6, 14, 255));
        C2D_SceneBegin(m_topTarget);
        renderTopHud(gun, fpsEstimate, audioActive, hiscoreReady);

        C2D_TargetClear(m_bottomTarget, C2D_Color32(0, 0, 0, 255));
        C2D_SceneBegin(m_bottomTarget);
        const BottomViewport vp = gun.bottomViewport();
        drawArcadeTexture(vp.x, vp.y, vp.w, vp.h, true);
    } else {
        // 2b) Modo 2 (Pixel-Perfect): 384x224 1:1 centrado en (8, 8) en GFX_TOP + mira visible
        C2D_TargetClear(m_topTarget, C2D_Color32(0, 0, 0, 255));
        C2D_SceneBegin(m_topTarget);
        drawArcadeTexture(8.0f, 8.0f, 384.0f, 224.0f, false);

        if (m_uiSheet && C2D_SpriteSheetCount(m_uiSheet) >= 2) {
            const size_t crossIdx = gun.triggerActive() ? 1 : 0;
            C2D_Image cross = C2D_SpriteSheetGetImage(m_uiSheet, crossIdx);
            const float cx = 8.0f + static_cast<float>(gun.gunX()) - 16.0f;
            const float cy = 8.0f + static_cast<float>(gun.gunY()) - 16.0f;
            C2D_DrawImageAt(cross, cx, cy, 0.0f, nullptr, 1.0f, 1.0f);
        }

        C2D_TargetClear(m_bottomTarget, C2D_Color32(4, 8, 16, 255));
        C2D_SceneBegin(m_bottomTarget);
        renderBottomTouchpad(gun);
    }

    C3D_FrameEnd(0);
}

} // namespace zp
