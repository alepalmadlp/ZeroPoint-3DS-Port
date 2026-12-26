#pragma once

#include <cstdint>

namespace zp {

class HiscoreManager {
public:
    // Bloque exacto de High Scores en Work RAM ($EF0000..$EFFFFF):
    // $EF1EB4..$EF1F53 (puntajes) + $EF1F54..$EF1F7B (iniciales "UNI\0".."ARS\0") = 200 bytes
    static constexpr uint32_t kRamOffset      = 0x1EB4;
    static constexpr uint32_t kSentinelOffset = 0x1F58; // "UNI\0" tras init en PC=0x001620..0x0016F4
    static constexpr uint32_t kDataSize       = 0x00C8; // 200 bytes

    void init();
    void tick(uint8_t* workRam, uint32_t frameCount);
    void flushOnExit(const uint8_t* workRam);

    bool isLoadedOrSaved() const { return m_hasSavedFile; }

private:
    struct FileHeader {
        char     magic[4];
        uint32_t version;
        uint32_t length;
        uint32_t crc32;
    };

    static uint32_t computeCrc32(const uint8_t* data, uint32_t len);
    bool loadFromSd(uint8_t* dest200);
    bool saveToSd(const uint8_t* src200);

    bool     m_bootReady    = false;
    bool     m_hasSavedFile = false;
    uint32_t m_lastCrc      = 0;
};

} // namespace zp
