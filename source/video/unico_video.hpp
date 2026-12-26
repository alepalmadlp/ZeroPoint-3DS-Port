#pragma once

#include "tile_cache.hpp"
#include "../input/lightgun_3ds.hpp"

#include <citro2d.h>
#include <cstdint>

namespace zp {

class UnicoVideo {
public:
    static constexpr int kArcadeWidth  = 384;
    static constexpr int kArcadeHeight = 224;

    // Tamaños exactos de memoria de video en unico.cpp (en palabras de 16 bits host-endian)
    static constexpr uint32_t kVramWords      = 0x6000; // 0xC000 bytes ($904000..$90FFFF)
    static constexpr uint32_t kScrollWords    = 11;     // 22 bytes     ($80010C..$800121)
    static constexpr uint32_t kSpriteRamWords = 0x400;  // 0x800 bytes  ($930000..$9307FF)
    static constexpr uint32_t kPalRamWords    = 0x4000; // 0x8000 bytes ($940000..$947FFF)

    bool init();
    void shutdown();

    // Acceso directo de registros de hardware Unico para el bus 68000 (Fase 4)
    uint16_t readVram16(uint32_t wordOffset) const { return m_vram[wordOffset % kVramWords]; }
    void     writeVram16(uint32_t wordOffset, uint16_t data, uint16_t memMask = 0xFFFFU);

    uint16_t readScroll16(uint32_t wordOffset) const { return m_scroll[wordOffset % kScrollWords]; }
    void     writeScroll16(uint32_t wordOffset, uint16_t data, uint16_t memMask = 0xFFFFU);

    uint16_t readSpriteRam16(uint32_t wordOffset) const { return m_spriteram[wordOffset % kSpriteRamWords]; }
    void     writeSpriteRam16(uint32_t wordOffset, uint16_t data, uint16_t memMask = 0xFFFFU);

    uint16_t readPalette16(uint32_t wordOffset) const { return m_palram[wordOffset % kPalRamWords]; }
    void     writePalette16(uint32_t wordOffset, uint16_t data, uint16_t memMask = 0xFFFFU);

    // Renderiza un frame completo a 60 FPS (composición 384x224 + presentación dual según modo)
    void renderFrame(const Lightgun3DS& gun, uint32_t frameCount, float fpsEstimate,
                     bool audioActive, bool hiscoreReady);

private:
    void drawTilemapLayer(int layerIdx);
    void drawSpritesByPriority(int targetPriority);
    void composeArcadeOffscreen();
    void drawArcadeTexture(float dstX, float dstY, float dstW, float dstH, bool linearFilter);
    void renderTopHud(const Lightgun3DS& gun, float fpsEstimate, bool audioActive, bool hiscoreReady);
    void renderBottomTouchpad(const Lightgun3DS& gun);

    TileCache m_tileCache{};

    // Memorias de video Unico
    uint16_t m_vram[kVramWords]{};
    uint16_t m_scroll[kScrollWords]{};
    uint16_t m_spriteram[kSpriteRamWords]{};
    uint16_t m_palram[kPalRamWords]{};
    uint32_t m_backdropColor = 0xFF000000U; // Pen 0x1F00 (color 0 de paleta 31)

    // Render targets físicos y offscreen (512x256 VRAM para contener 384x224)
    C3D_RenderTarget* m_topTarget    = nullptr;
    C3D_RenderTarget* m_bottomTarget = nullptr;
    C3D_RenderTarget* m_arcadeTarget = nullptr;
    C3D_Tex           m_arcadeTex{};
    bool              m_arcadeTexInit = false;
    Tex3DS_SubTexture m_arcadeSubtex{};

    // Sprites UI nativos (romfs:/gfx/ui_hud.t3x) y texto HUD
    C2D_SpriteSheet m_uiSheet   = nullptr;
    C2D_TextBuf     m_textBuf   = nullptr;
};

} // namespace zp
