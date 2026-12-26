#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

namespace zp {

class Oki6295 {
public:
    static constexpr uint32_t kRomSize       = 0x80000; // 512 KB (zero_1.bin)
    static constexpr uint32_t kAddrMask      = 0x3FFFF; // 256 KB OKI6295 window
    static constexpr double   kNativeRateHz  = 1000000.0 / 132.0; // 7575.7576 Hz (PIN7_HIGH)

    bool init(const char* romPath = "romfs:/snd/oki_rom.bin");
    void reset();

    // Llamados desde Core 0 (sombra instantánea para $800189 status_r)
    uint8_t readStatus() const {
        return static_cast<uint8_t>(0xF0U | (m_activeMask.load(std::memory_order_relaxed) & 0x0FU));
    }
    void onCore0WriteCommand(uint8_t data);

    // Llamados desde el hilo de audio (síntesis ADPCM 4 voces)
    void applyBankOnAudioThread(uint8_t bank);
    void applyCommandOnAudioThread(uint8_t data);
    int32_t clockSample();

private:
    struct Voice {
        bool     playing    = false;
        uint32_t addr       = 0;
        uint32_t stopAddr   = 0;
        bool     highNibble = true;
        int32_t  signal     = 0;   // 12-bit signed [-2048, +2047]
        int32_t  stepIdx    = 0;   // 0..48
        int32_t  volume     = 32;  // 0..32
    };

    inline uint8_t readRomByte(uint32_t addr) const {
        addr &= kAddrMask;
        if (addr < 0x20000U) {
            return m_rom[addr];
        }
        return m_rom[0x20000U + (static_cast<uint32_t>(m_bank & 1U) * 0x20000U) + (addr - 0x20000U)];
    }

    int32_t decodeNibble(Voice& v, uint8_t nibble);

    std::vector<uint8_t> m_rom;
    Voice                m_voices[4]{};
    uint8_t              m_bank          = 0;

    // Estado de comando de 2 bytes en hilo de audio
    bool                 m_cmdPending    = false;
    uint8_t              m_latchedPhrase = 0;

    // Sombra de comando de 2 bytes en Core 0
    bool                 m_core0Pending  = false;
    uint8_t              m_core0Phrase   = 0;

    std::atomic<uint8_t> m_activeMask{0};
};

} // namespace zp
