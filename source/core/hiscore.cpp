#include "hiscore.hpp"

#include <cstdio>
#include <cstring>
#include <sys/stat.h>

namespace zp {

namespace {
constexpr const char* kDirRoot    = "sdmc:/3ds";
constexpr const char* kDirApp     = "sdmc:/3ds/zeropoint";
constexpr const char* kFilePath   = "sdmc:/3ds/zeropoint/hiscore.dat";
constexpr uint32_t    kFileVer    = 1;
} // namespace

void HiscoreManager::init() {
    m_bootReady    = false;
    m_hasSavedFile = false;
    m_lastCrc      = 0;

    mkdir(kDirRoot, 0777);
    mkdir(kDirApp, 0777);
}

uint32_t HiscoreManager::computeCrc32(const uint8_t* data, uint32_t len) {
    uint32_t crc = 0xFFFFFFFFU;
    for (uint32_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            const uint32_t mask = -(crc & 1U);
            crc = (crc >> 1U) ^ (0xEDB88320U & mask);
        }
    }
    return ~crc;
}

bool HiscoreManager::loadFromSd(uint8_t* dest200) {
    FILE* fp = std::fopen(kFilePath, "rb");
    if (!fp) {
        return false;
    }

    FileHeader hdr{};
    uint8_t buf[kDataSize]{};
    const bool okRead = (std::fread(&hdr, sizeof(hdr), 1, fp) == 1) &&
                        (std::fread(buf, 1, kDataSize, fp) == kDataSize);
    std::fclose(fp);

    if (!okRead) {
        return false;
    }
    if (std::memcmp(hdr.magic, "ZPHS", 4) != 0 || hdr.version != kFileVer || hdr.length != kDataSize) {
        return false;
    }
    if (computeCrc32(buf, kDataSize) != hdr.crc32) {
        return false;
    }

    std::memcpy(dest200, buf, kDataSize);
    return true;
}

bool HiscoreManager::saveToSd(const uint8_t* src200) {
    mkdir(kDirRoot, 0777);
    mkdir(kDirApp, 0777);

    FileHeader hdr{};
    std::memcpy(hdr.magic, "ZPHS", 4);
    hdr.version = kFileVer;
    hdr.length  = kDataSize;
    hdr.crc32   = computeCrc32(src200, kDataSize);

    FILE* fp = std::fopen(kFilePath, "wb");
    if (!fp) {
        return false;
    }
    const bool okWrite = (std::fwrite(&hdr, sizeof(hdr), 1, fp) == 1) &&
                         (std::fwrite(src200, 1, kDataSize, fp) == kDataSize);
    std::fclose(fp);
    return okWrite;
}

void HiscoreManager::tick(uint8_t* workRam, uint32_t frameCount) {
    if (!workRam) {
        return;
    }

    if (!m_bootReady) {
        // Esperar a que la rutina de arranque (PC=0x001620..0x0016F4) escriba "UNI\0" en $EF1F58
        if (frameCount >= 10 && std::memcmp(workRam + kSentinelOffset, "UNI\0", 4) == 0) {
            if (loadFromSd(workRam + kRamOffset)) {
                m_hasSavedFile = true;
            }
            m_lastCrc   = computeCrc32(workRam + kRamOffset, kDataSize);
            m_bootReady = true;
        }
        return;
    }

    // Revisar cambios cada ~2 segundos (120 frames)
    if ((frameCount % 120U) == 0U) {
        const uint8_t c0 = workRam[kSentinelOffset];
        if (c0 >= 0x20U && c0 <= 0x7EU) {
            const uint32_t crc = computeCrc32(workRam + kRamOffset, kDataSize);
            if (crc != m_lastCrc) {
                if (saveToSd(workRam + kRamOffset)) {
                    m_lastCrc      = crc;
                    m_hasSavedFile = true;
                }
            }
        }
    }
}

void HiscoreManager::flushOnExit(const uint8_t* workRam) {
    if (!m_bootReady || !workRam) {
        return;
    }
    const uint8_t c0 = workRam[kSentinelOffset];
    if (c0 >= 0x20U && c0 <= 0x7EU) {
        const uint32_t crc = computeCrc32(workRam + kRamOffset, kDataSize);
        if (crc != m_lastCrc) {
            if (saveToSd(workRam + kRamOffset)) {
                m_lastCrc      = crc;
                m_hasSavedFile = true;
            }
        }
    }
}

} // namespace zp
