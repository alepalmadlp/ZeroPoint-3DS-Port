#pragma once

#include <citro2d.h>
#include <cstdint>

namespace zp {

enum class TileDomain : uint8_t {
    Sprite  = 0,
    Tilemap = 1,
};

class TileCache {
public:
    static constexpr uint32_t kSheetsPerDomain = 8;
    static constexpr uint32_t kTilesPerSheet   = 4096; // 64 x 64 tiles of 16x16 in 1024x1024
    static constexpr uint32_t kTilesPerDomain  = kSheetsPerDomain * kTilesPerSheet; // 32,768
    static constexpr uint32_t kNumPalettes     = 32;
    static constexpr uint32_t kColorsPerPal    = 256;

    static constexpr uint32_t kNumAtlases      = 2;
    static constexpr uint32_t kSlotsPerAtlas   = 4096; // 1024x1024 RGBA5551 (2 MB each)
    static constexpr uint32_t kTotalSlots      = kNumAtlases * kSlotsPerAtlas; // 8,192 slots
    static constexpr uint32_t kHashBuckets     = 16384; // Power of 2 (load factor <= 0.5)

    bool init();
    void shutdown();

    void setPaletteColor(uint32_t palId, uint32_t pen, uint8_t r8, uint8_t g8, uint8_t b8);

    inline bool isTileEmpty(TileDomain domain, uint16_t code) const {
        const uint32_t c = code & 0x7FFFU;
        const uint32_t d = static_cast<uint32_t>(domain);
        return (m_nonEmptyBits[d][c >> 5] & (1U << (c & 31U))) == 0;
    }

    // Obtiene (o colorea en caché LRU) el C2D_Image RGBA5551 para (domain, code, palId)
    C2D_Image getTileImage(TileDomain domain, uint16_t code, uint8_t palId);

    // Ejecuta GSPGPU_FlushDataCache solo si hubo escrituras en el frame y acotado al rango sucio
    void flushDirty();

    uint32_t frameUploads() const { return m_frameUploads; }
    void resetFrameStats() { m_frameUploads = 0; }

private:
    struct Atlas {
        C3D_Tex  tex{};
        bool     initialized  = false;
        bool     dirty        = false;
        uint32_t minDirtyByte = 0xFFFFFFFFU;
        uint32_t maxDirtyByte = 0;
    };

    struct CacheSlot {
        uint32_t key      = 0xFFFFFFFFU; // (domain << 20) | (palId << 15) | code
        uint32_t palGen   = 0;
        uint16_t lruPrev  = 0;
        uint16_t lruNext  = 0;
        int16_t  hashNext = -1;
    };

    bool loadDomainSheets(TileDomain domain, const char* prefix);
    void touchSlot(uint16_t slotIdx);
    void uploadSlot(uint16_t slotIdx, TileDomain domain, uint16_t code, uint8_t palId);
    void hashRemove(uint16_t slotIdx, uint32_t key);
    void hashInsert(uint16_t slotIdx, uint32_t key);

    static inline uint32_t makeKey(TileDomain domain, uint16_t code, uint8_t palId) {
        return (static_cast<uint32_t>(domain) << 20) |
               ((static_cast<uint32_t>(palId) & 0x1FU) << 15) |
               (static_cast<uint32_t>(code) & 0x7FFFU);
    }

    static inline uint32_t hashKey(uint32_t key) {
        uint32_t h = key * 0x9E3779B1U;
        return (h ^ (h >> 15)) & (kHashBuckets - 1U);
    }

    // 16 hojas GPU_A8 copiadas a heap estándar (16 MB total; 0 bytes de Linear RAM retenidos)
    uint8_t* m_sheets[2][kSheetsPerDomain]{};
    uint32_t m_nonEmptyBits[2][kTilesPerDomain / 32]{};

    // 32 paletas dinámicas de 256 entradas pre-convertidas a GPU_RGBA5551
    uint16_t m_pal5551[kNumPalettes][kColorsPerPal]{};
    uint32_t m_palGen[kNumPalettes]{};

    // 2 atlas dinámicos 1024x1024 RGBA5551 en Linear RAM (4 MB total)
    Atlas             m_atlases[kNumAtlases]{};
    Tex3DS_SubTexture m_subtex[kTotalSlots]{};
    CacheSlot         m_slots[kTotalSlots]{};
    int16_t           m_hashHead[kHashBuckets]{};

    uint16_t m_lruHead      = 0; // MRU
    uint16_t m_lruTail      = 0; // LRU
    uint32_t m_frameUploads = 0;
};

} // namespace zp
