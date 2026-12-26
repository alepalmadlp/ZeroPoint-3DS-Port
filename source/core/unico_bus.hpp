#pragma once

#include "../audio/audio_ndsp.hpp"
#include "../input/lightgun_3ds.hpp"
#include "../video/unico_video.hpp"

#include <cstdint>
#include <vector>

namespace zp {

class UnicoBus {
public:
    static constexpr uint32_t kRomSize     = 0x100000; // 1 MB (zero_2 + zero_3)
    static constexpr uint32_t kWorkRamSize = 0x010000; // 64 KB ($EF0000..$EFFFFF)
    static constexpr uint32_t kAuxRamSize  = 0x004000; // 16 KB ($920000..$923FFF)

    // MC68000 @ 16 MHz / 60 Hz = 266,667 ciclos/frame
    static constexpr int kActiveCyclesPerFrame = 240000;
    static constexpr int kVblankCyclesPerFrame =  26667;

    UnicoBus(UnicoVideo& video, Lightgun3DS& gun, AudioNdsp& audio);
    ~UnicoBus();

    bool init(const char* romPath = "romfs:/rom/cpu_68k.bin");
    void shutdown();

    void runFrame();

    uint8_t* workRam() { return m_workRam; }
    const uint8_t* workRam() const { return m_workRam; }
    uint32_t frameCount() const { return m_frameCount; }

    // Accesos del bus 68000 invocados por los callbacks C de Musashi
    uint8_t  read8(uint32_t addr);
    uint16_t read16(uint32_t addr);
    uint32_t read32(uint32_t addr);

    void write8(uint32_t addr, uint8_t val);
    void write16(uint32_t addr, uint16_t val);
    void write32(uint32_t addr, uint32_t val);

private:
    uint8_t  readSlow8(uint32_t addr);
    uint16_t readSlow16(uint32_t addr);
    void     writeSlow8(uint32_t addr, uint8_t val);
    void     writeSlow16(uint32_t addr, uint16_t val, uint16_t memMask);

    UnicoVideo&  m_video;
    Lightgun3DS& m_gun;
    AudioNdsp&   m_audio;

    std::vector<uint8_t> m_rom;
    uint8_t              m_workRam[kWorkRamSize]{};
    uint8_t              m_auxRam[kAuxRamSize]{};

    uint16_t m_dsw1       = 0x08FFU; // 1C/1C, Demo Sounds ON (fábrica unico.cpp)
    uint16_t m_dsw2       = 0x00FFU; // Normal, 3 vidas (fábrica unico.cpp)
    uint32_t m_frameCount = 0;
    bool     m_initialized = false;
};

} // namespace zp
