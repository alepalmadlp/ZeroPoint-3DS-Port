#include "tile_cache.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace zp {

bool TileCache::loadDomainSheets(TileDomain domain, const char* prefix) {
    const uint32_t d = static_cast<uint32_t>(domain);
    constexpr size_t kSheetBytes = 1024 * 1024; // 1024x1024 GPU_A8 (1 byte/px, Morton 8x8)

    for (uint32_t s = 0; s < kSheetsPerDomain; ++s) {
        char path[64];
        std::snprintf(path, sizeof(path), "romfs:/gfx/%s_%02lu.t3x", prefix, static_cast<unsigned long>(s));

        FILE* fp = std::fopen(path, "rb");
        if (!fp) {
            return false;
        }

        C3D_Tex tmpTex{};
        Tex3DS_Texture t3x = Tex3DS_TextureImportStdio(fp, &tmpTex, nullptr, false);
        std::fclose(fp);
        if (!t3x || !tmpTex.data || tmpTex.size < kSheetBytes) {
            if (t3x) Tex3DS_TextureFree(t3x);
            if (tmpTex.data) C3D_TexDelete(&tmpTex);
            return false;
        }

        // Optimización #1: copiar buffer Morton 8x8 a heap estándar y liberar Linear RAM inmediatamente
        uint8_t* heapBuf = static_cast<uint8_t*>(std::malloc(kSheetBytes));
        if (!heapBuf) {
            Tex3DS_TextureFree(t3x);
            C3D_TexDelete(&tmpTex);
            return false;
        }
        std::memcpy(heapBuf, tmpTex.data, kSheetBytes);

        Tex3DS_TextureFree(t3x);
        C3D_TexDelete(&tmpTex);

        m_sheets[d][s] = heapBuf;

        // Precalcular máscara de tiles no vacíos (algún byte != 0x00 en sus 4 bloques Morton 8x8)
        for (uint32_t localTile = 0; localTile < kTilesPerSheet; ++localTile) {
            const uint32_t tx = localTile & 63U;
            const uint32_t ty = localTile >> 6U;
            const uint32_t topOff = ((ty * 2U + 0U) * 128U + tx * 2U) * 64U;
            const uint32_t botOff = ((ty * 2U + 1U) * 128U + tx * 2U) * 64U;

            const uint64_t* pTop = reinterpret_cast<const uint64_t*>(heapBuf + topOff);
            const uint64_t* pBot = reinterpret_cast<const uint64_t*>(heapBuf + botOff);
            uint64_t anyNonZero = 0;
            for (int i = 0; i < 16; ++i) {
                anyNonZero |= pTop[i] | pBot[i];
            }
            if (anyNonZero != 0) {
                const uint32_t globalCode = s * kTilesPerSheet + localTile;
                m_nonEmptyBits[d][globalCode >> 5] |= (1U << (globalCode & 31U));
            }
        }
    }
    return true;
}

bool TileCache::init() {
    std::memset(m_nonEmptyBits, 0, sizeof(m_nonEmptyBits));
    std::memset(m_pal5551, 0, sizeof(m_pal5551));
    for (uint32_t p = 0; p < kNumPalettes; ++p) {
        m_palGen[p] = 1;
    }

    if (!loadDomainSheets(TileDomain::Sprite, "sprites")) {
        shutdown();
        return false;
    }
    if (!loadDomainSheets(TileDomain::Tilemap, "tiles")) {
        shutdown();
        return false;
    }

    for (uint32_t a = 0; a < kNumAtlases; ++a) {
        if (!C3D_TexInit(&m_atlases[a].tex, 1024, 1024, GPU_RGBA5551)) {
            shutdown();
            return false;
        }
        m_atlases[a].initialized = true;
        C3D_TexSetFilter(&m_atlases[a].tex, GPU_NEAREST, GPU_NEAREST);
        C3D_TexSetWrap(&m_atlases[a].tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        std::memset(m_atlases[a].tex.data, 0, m_atlases[a].tex.size);
        GSPGPU_FlushDataCache(m_atlases[a].tex.data, m_atlases[a].tex.size);
        m_atlases[a].dirty        = false;
        m_atlases[a].minDirtyByte = 0xFFFFFFFFU;
        m_atlases[a].maxDirtyByte = 0;
    }

    for (uint32_t b = 0; b < kHashBuckets; ++b) {
        m_hashHead[b] = -1;
    }

    // Inicializar lista doblemente enlazada LRU y subtexturas PICA200 (top > bottom, sin rotación)
    for (uint32_t i = 0; i < kTotalSlots; ++i) {
        const uint32_t localSlot = i & (kSlotsPerAtlas - 1U);
        const uint32_t sx = (localSlot & 63U) * 16U;
        const uint32_t sy = (localSlot >> 6U) * 16U;

        m_subtex[i].width  = 16;
        m_subtex[i].height = 16;
        m_subtex[i].left   = static_cast<float>(sx) / 1024.0f;
        m_subtex[i].right  = static_cast<float>(sx + 16U) / 1024.0f;
        m_subtex[i].top    = 1.0f - (static_cast<float>(sy) / 1024.0f);
        m_subtex[i].bottom = 1.0f - (static_cast<float>(sy + 16U) / 1024.0f);

        m_slots[i].key      = 0xFFFFFFFFU;
        m_slots[i].palGen   = 0;
        m_slots[i].lruPrev  = (i == 0) ? 0 : static_cast<uint16_t>(i - 1);
        m_slots[i].lruNext  = (i + 1 == kTotalSlots) ? static_cast<uint16_t>(i) : static_cast<uint16_t>(i + 1);
        m_slots[i].hashNext = -1;
    }
    m_lruHead = 0;
    m_lruTail = static_cast<uint16_t>(kTotalSlots - 1);
    return true;
}

void TileCache::shutdown() {
    for (uint32_t a = 0; a < kNumAtlases; ++a) {
        if (m_atlases[a].initialized) {
            C3D_TexDelete(&m_atlases[a].tex);
            m_atlases[a].initialized = false;
        }
    }
    for (uint32_t d = 0; d < 2; ++d) {
        for (uint32_t s = 0; s < kSheetsPerDomain; ++s) {
            if (m_sheets[d][s]) {
                std::free(m_sheets[d][s]);
                m_sheets[d][s] = nullptr;
            }
        }
    }
}

void TileCache::setPaletteColor(uint32_t palId, uint32_t pen, uint8_t r8, uint8_t g8, uint8_t b8) {
    if (palId >= kNumPalettes || pen >= kColorsPerPal) {
        return;
    }
    // Pen 0x00 es siempre transparente en tilemaps y sprites de unico.cpp
    uint16_t rgba5551 = 0x0000;
    if (pen != 0) {
        const uint16_t r5 = static_cast<uint16_t>(r8 >> 3);
        const uint16_t g5 = static_cast<uint16_t>(g8 >> 3);
        const uint16_t b5 = static_cast<uint16_t>(b8 >> 3);
        rgba5551 = static_cast<uint16_t>((r5 << 11) | (g5 << 6) | (b5 << 1) | 1U);
    }
    if (m_pal5551[palId][pen] != rgba5551) {
        m_pal5551[palId][pen] = rgba5551;
        ++m_palGen[palId];
    }
}

void TileCache::touchSlot(uint16_t slotIdx) {
    if (slotIdx == m_lruHead) {
        return;
    }
    CacheSlot& s = m_slots[slotIdx];
    const uint16_t prev = s.lruPrev;
    const uint16_t next = s.lruNext;

    m_slots[prev].lruNext = next;
    if (slotIdx == m_lruTail) {
        m_lruTail = prev;
    } else {
        m_slots[next].lruPrev = prev;
    }

    s.lruPrev = slotIdx;
    s.lruNext = m_lruHead;
    m_slots[m_lruHead].lruPrev = slotIdx;
    m_lruHead = slotIdx;
}

void TileCache::hashRemove(uint16_t slotIdx, uint32_t key) {
    if (key == 0xFFFFFFFFU) {
        return;
    }
    const uint32_t b = hashKey(key);
    int16_t cur = m_hashHead[b];
    int16_t prev = -1;
    while (cur >= 0) {
        if (static_cast<uint16_t>(cur) == slotIdx) {
            if (prev < 0) {
                m_hashHead[b] = m_slots[cur].hashNext;
            } else {
                m_slots[prev].hashNext = m_slots[cur].hashNext;
            }
            m_slots[cur].hashNext = -1;
            return;
        }
        prev = cur;
        cur = m_slots[cur].hashNext;
    }
}

void TileCache::hashInsert(uint16_t slotIdx, uint32_t key) {
    const uint32_t b = hashKey(key);
    m_slots[slotIdx].hashNext = m_hashHead[b];
    m_hashHead[b] = static_cast<int16_t>(slotIdx);
}

void TileCache::uploadSlot(uint16_t slotIdx, TileDomain domain, uint16_t code, uint8_t palId) {
    const uint32_t d         = static_cast<uint32_t>(domain);
    const uint32_t c         = code & 0x7FFFU;
    const uint32_t sheetIdx  = c >> 12U;
    const uint32_t localTile = c & 0xFFFU;
    const uint32_t srcTx     = localTile & 63U;
    const uint32_t srcTy     = localTile >> 6U;

    const uint8_t* sheet = m_sheets[d][sheetIdx];
    const uint8_t* srcTop = sheet + ((srcTy * 2U + 0U) * 128U + srcTx * 2U) * 64U;
    const uint8_t* srcBot = sheet + ((srcTy * 2U + 1U) * 128U + srcTx * 2U) * 64U;

    const uint32_t atlasIdx  = slotIdx >> 12U;
    const uint32_t localSlot = slotIdx & 0xFFFU;
    const uint32_t dstTx     = localSlot & 63U;
    const uint32_t dstTy     = localSlot >> 6U;

    Atlas& atlas = m_atlases[atlasIdx];
    uint16_t* dstBase = static_cast<uint16_t*>(atlas.tex.data);
    const uint32_t dstTopElem = ((dstTy * 2U + 0U) * 128U + dstTx * 2U) * 64U;
    const uint32_t dstBotElem = ((dstTy * 2U + 1U) * 128U + dstTx * 2U) * 64U;

    uint16_t* dstTop = dstBase + dstTopElem;
    uint16_t* dstBot = dstBase + dstBotElem;
    const uint16_t* pal = m_pal5551[palId & 0x1FU];

    // Tanto GPU_A8 como GPU_RGBA5551 están en orden Morton 8x8 idéntico: copia indexada lineal directa
    for (uint32_t i = 0; i < 128U; i += 4U) {
        dstTop[i + 0] = pal[srcTop[i + 0]];
        dstTop[i + 1] = pal[srcTop[i + 1]];
        dstTop[i + 2] = pal[srcTop[i + 2]];
        dstTop[i + 3] = pal[srcTop[i + 3]];

        dstBot[i + 0] = pal[srcBot[i + 0]];
        dstBot[i + 1] = pal[srcBot[i + 1]];
        dstBot[i + 2] = pal[srcBot[i + 2]];
        dstBot[i + 3] = pal[srcBot[i + 3]];
    }

    // Optimización #2: registrar rango exacto modificado para flush selectivo al final del frame
    const uint32_t byteStart = dstTopElem * sizeof(uint16_t);
    const uint32_t byteEnd   = (dstBotElem + 128U) * sizeof(uint16_t);
    atlas.dirty = true;
    if (byteStart < atlas.minDirtyByte) atlas.minDirtyByte = byteStart;
    if (byteEnd   > atlas.maxDirtyByte) atlas.maxDirtyByte = byteEnd;

    ++m_frameUploads;
}

C2D_Image TileCache::getTileImage(TileDomain domain, uint16_t code, uint8_t palId) {
    const uint8_t  p      = palId & 0x1FU;
    const uint16_t c      = code & 0x7FFFU;
    const uint32_t key    = makeKey(domain, c, p);
    const uint32_t curGen = m_palGen[p];

    int16_t cur = m_hashHead[hashKey(key)];
    while (cur >= 0) {
        CacheSlot& slot = m_slots[cur];
        if (slot.key == key) {
            const uint16_t slotIdx = static_cast<uint16_t>(cur);
            if (slot.palGen != curGen) {
                uploadSlot(slotIdx, domain, c, p);
                slot.palGen = curGen;
            }
            touchSlot(slotIdx);
            return C2D_Image{ &m_atlases[slotIdx >> 12U].tex, &m_subtex[slotIdx] };
        }
        cur = slot.hashNext;
    }

    // Cache miss: reutilizar el slot menos recientemente usado (tail)
    const uint16_t victim = m_lruTail;
    CacheSlot& slot = m_slots[victim];
    if (slot.key != 0xFFFFFFFFU) {
        hashRemove(victim, slot.key);
    }
    slot.key    = key;
    slot.palGen = curGen;
    hashInsert(victim, key);
    uploadSlot(victim, domain, c, p);
    touchSlot(victim);

    return C2D_Image{ &m_atlases[victim >> 12U].tex, &m_subtex[victim] };
}

void TileCache::flushDirty() {
    for (uint32_t a = 0; a < kNumAtlases; ++a) {
        Atlas& atlas = m_atlases[a];
        if (atlas.dirty && atlas.maxDirtyByte > atlas.minDirtyByte) {
            uint8_t* base = static_cast<uint8_t*>(atlas.tex.data);
            GSPGPU_FlushDataCache(base + atlas.minDirtyByte, atlas.maxDirtyByte - atlas.minDirtyByte);
            atlas.dirty        = false;
            atlas.minDirtyByte = 0xFFFFFFFFU;
            atlas.maxDirtyByte = 0;
        }
    }
}

} // namespace zp
