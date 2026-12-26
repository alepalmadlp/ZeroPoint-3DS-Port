#include "oki6295.hpp"

#include <cstdio>

namespace zp {

namespace {

constexpr int8_t kIndexShift[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

constexpr int16_t kStepSize[49] = {
    16, 17, 19, 21, 23, 25, 28, 31, 34, 37,
    41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253,
    279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
    724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552
};

// Tabla exacta de atenuación de 16 pasos de MAME okim6295 (escala /32)
constexpr int32_t kVolumeTable[16] = {
    32, 22, 16, 11, 8, 6, 4, 3,
     2,  0,  0,  0, 0, 0, 0, 0
};

} // namespace

bool Oki6295::init(const char* romPath) {
    FILE* fp = std::fopen(romPath, "rb");
    if (!fp) {
        return false;
    }
    m_rom.resize(kRomSize);
    const size_t got = std::fread(m_rom.data(), 1, kRomSize, fp);
    std::fclose(fp);
    if (got != kRomSize) {
        m_rom.clear();
        return false;
    }
    reset();
    return true;
}

void Oki6295::reset() {
    for (int i = 0; i < 4; ++i) {
        m_voices[i] = Voice{};
    }
    m_bank          = 0;
    m_cmdPending    = false;
    m_latchedPhrase = 0;
    m_core0Pending  = false;
    m_core0Phrase   = 0;
    m_activeMask.store(0, std::memory_order_relaxed);
}

void Oki6295::onCore0WriteCommand(uint8_t data) {
    if (!m_core0Pending) {
        if (data & 0x80U) {
            m_core0Phrase  = data & 0x7FU;
            m_core0Pending = true;
        } else {
            const uint8_t stopMask = static_cast<uint8_t>((data >> 3U) & 0x0FU);
            m_activeMask.fetch_and(static_cast<uint8_t>(~stopMask), std::memory_order_relaxed);
        }
    } else {
        m_core0Pending = false;
        const uint8_t voiceMask = static_cast<uint8_t>((data >> 4U) & 0x0FU);
        if (m_core0Phrase != 0 && m_rom.size() == kRomSize) {
            const uint32_t base = static_cast<uint32_t>(m_core0Phrase) * 8U;
            const uint32_t start = ((static_cast<uint32_t>(m_rom[base + 0]) << 16U) |
                                    (static_cast<uint32_t>(m_rom[base + 1]) <<  8U) |
                                     static_cast<uint32_t>(m_rom[base + 2])) & kAddrMask;
            const uint32_t stop  = ((static_cast<uint32_t>(m_rom[base + 3]) << 16U) |
                                    (static_cast<uint32_t>(m_rom[base + 4]) <<  8U) |
                                     static_cast<uint32_t>(m_rom[base + 5])) & kAddrMask;
            if (start < stop) {
                m_activeMask.fetch_or(voiceMask, std::memory_order_relaxed);
            }
        }
    }
}

void Oki6295::applyBankOnAudioThread(uint8_t bank) {
    m_bank = bank & 1U;
}

void Oki6295::applyCommandOnAudioThread(uint8_t data) {
    if (m_rom.size() != kRomSize) {
        return;
    }

    if (!m_cmdPending) {
        if (data & 0x80U) {
            m_latchedPhrase = data & 0x7FU;
            m_cmdPending    = true;
        } else {
            const uint8_t stopMask = static_cast<uint8_t>((data >> 3U) & 0x0FU);
            for (int v = 0; v < 4; ++v) {
                if (stopMask & (1U << v)) {
                    m_voices[v].playing = false;
                }
            }
            m_activeMask.fetch_and(static_cast<uint8_t>(~stopMask), std::memory_order_relaxed);
        }
        return;
    }

    m_cmdPending = false;
    const uint8_t voiceMask = static_cast<uint8_t>((data >> 4U) & 0x0FU);
    const uint8_t volIdx    = data & 0x0FU;
    if (m_latchedPhrase == 0) {
        return;
    }

    // Directorio de frases siempre reside en los 128 KB fijos (0x00000..0x003FF)
    const uint32_t base  = static_cast<uint32_t>(m_latchedPhrase) * 8U;
    const uint32_t start = ((static_cast<uint32_t>(m_rom[base + 0]) << 16U) |
                            (static_cast<uint32_t>(m_rom[base + 1]) <<  8U) |
                             static_cast<uint32_t>(m_rom[base + 2])) & kAddrMask;
    const uint32_t stop  = ((static_cast<uint32_t>(m_rom[base + 3]) << 16U) |
                            (static_cast<uint32_t>(m_rom[base + 4]) <<  8U) |
                             static_cast<uint32_t>(m_rom[base + 5])) & kAddrMask;
    if (start >= stop) {
        return;
    }

    for (int v = 0; v < 4; ++v) {
        if (voiceMask & (1U << v)) {
            Voice& vc     = m_voices[v];
            vc.playing    = true;
            vc.addr       = start;
            vc.stopAddr   = stop;
            vc.highNibble = true;
            vc.signal     = 0;
            vc.stepIdx    = 0;
            vc.volume     = kVolumeTable[volIdx];
            m_activeMask.fetch_or(static_cast<uint8_t>(1U << v), std::memory_order_relaxed);
        }
    }
}

int32_t Oki6295::decodeNibble(Voice& v, uint8_t nibble) {
    const int32_t step = kStepSize[v.stepIdx];
    int32_t diff = step >> 3;
    if (nibble & 1U) diff += step >> 2;
    if (nibble & 2U) diff += step >> 1;
    if (nibble & 4U) diff += step;

    if (nibble & 8U) {
        v.signal -= diff;
    } else {
        v.signal += diff;
    }

    if (v.signal > 2047)  v.signal = 2047;
    if (v.signal < -2048) v.signal = -2048;

    v.stepIdx += kIndexShift[nibble & 7U];
    if (v.stepIdx < 0)  v.stepIdx = 0;
    if (v.stepIdx > 48) v.stepIdx = 48;

    return v.signal;
}

int32_t Oki6295::clockSample() {
    if (m_rom.size() != kRomSize) {
        return 0;
    }

    int32_t sum = 0;
    for (int v = 0; v < 4; ++v) {
        Voice& vc = m_voices[v];
        if (!vc.playing) {
            continue;
        }

        const uint8_t raw = readRomByte(vc.addr);
        uint8_t nib = 0;
        if (vc.highNibble) {
            nib = (raw >> 4U) & 0x0FU;
            vc.highNibble = false;
        } else {
            nib = raw & 0x0FU;
            vc.highNibble = true;
            if (vc.addr >= vc.stopAddr) {
                vc.playing = false;
                m_activeMask.fetch_and(static_cast<uint8_t>(~(1U << v)), std::memory_order_relaxed);
            } else {
                ++vc.addr;
            }
        }

        const int32_t s12 = decodeNibble(vc, nib);
        // Escalar 12-bit signed * (volume / 32) a rango ~16-bit
        sum += (s12 * vc.volume) >> 2;
    }
    return sum;
}

} // namespace zp
