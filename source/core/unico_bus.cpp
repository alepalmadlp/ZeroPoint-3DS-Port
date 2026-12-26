#include "unico_bus.hpp"

#include <cstdio>
#include <cstring>

extern "C" {
#include "../cpu/musashi/m68k.h"
}

namespace {
zp::UnicoBus* g_activeBus = nullptr;
} // namespace

extern "C" {

unsigned int m68k_read_memory_8(unsigned int address) {
    return g_activeBus ? g_activeBus->read8(address) : 0xFFU;
}

unsigned int m68k_read_memory_16(unsigned int address) {
    return g_activeBus ? g_activeBus->read16(address) : 0xFFFFU;
}

unsigned int m68k_read_memory_32(unsigned int address) {
    return g_activeBus ? g_activeBus->read32(address) : 0xFFFFFFFFU;
}

void m68k_write_memory_8(unsigned int address, unsigned int value) {
    if (g_activeBus) {
        g_activeBus->write8(address, static_cast<uint8_t>(value));
    }
}

void m68k_write_memory_16(unsigned int address, unsigned int value) {
    if (g_activeBus) {
        g_activeBus->write16(address, static_cast<uint16_t>(value));
    }
}

void m68k_write_memory_32(unsigned int address, unsigned int value) {
    if (g_activeBus) {
        g_activeBus->write32(address, static_cast<uint32_t>(value));
    }
}

} // extern "C"

namespace zp {

UnicoBus::UnicoBus(UnicoVideo& video, Lightgun3DS& gun, AudioNdsp& audio)
    : m_video(video)
    , m_gun(gun)
    , m_audio(audio) {}

UnicoBus::~UnicoBus() {
    shutdown();
}

bool UnicoBus::init(const char* romPath) {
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

    std::memset(m_workRam, 0, sizeof(m_workRam));
    std::memset(m_auxRam, 0, sizeof(m_auxRam));
    m_frameCount  = 0;
    g_activeBus   = this;

    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
    m68k_pulse_reset();

    m_initialized = true;
    return true;
}

void UnicoBus::shutdown() {
    if (g_activeBus == this) {
        g_activeBus = nullptr;
    }
    m_initialized = false;
    m_rom.clear();
    m_rom.shrink_to_fit();
}

void UnicoBus::runFrame() {
    if (!m_initialized) {
        return;
    }

    // 6 tajadas de escaneo activo (240,000 ciclos)
    constexpr int kSlices = 6;
    constexpr int kSliceCycles = kActiveCyclesPerFrame / kSlices;
    for (int i = 0; i < kSlices; ++i) {
        const int ran = m68k_execute(kSliceCycles);
        if (ran > 0) {
            m_audio.advanceOplTimers(static_cast<uint32_t>(ran));
        }
    }

    // VBlank IRQ2 (autovector + auto-clear) + 26,667 ciclos de VBlank antes del render GPU
    m68k_set_irq(M68K_IRQ_2);
    const int ranVb = m68k_execute(kVblankCyclesPerFrame);
    if (ranVb > 0) {
        m_audio.advanceOplTimers(static_cast<uint32_t>(ranVb));
    }

    ++m_frameCount;
}

uint8_t UnicoBus::read8(uint32_t addr) {
    addr &= 0xFFFFFFU;
    if (addr < kRomSize) {
        return m_rom[addr];
    }
    if ((addr & 0xFF0000U) == 0xEF0000U) {
        return m_workRam[addr & 0xFFFFU];
    }
    return readSlow8(addr);
}

uint16_t UnicoBus::read16(uint32_t addr) {
    addr &= 0xFFFFFFU;
    if (addr < kRomSize) {
        uint16_t raw;
        std::memcpy(&raw, &m_rom[addr & ~1U], sizeof(raw));
        return __builtin_bswap16(raw);
    }
    if ((addr & 0xFF0000U) == 0xEF0000U) {
        uint16_t raw;
        std::memcpy(&raw, &m_workRam[(addr & 0xFFFFU) & ~1U], sizeof(raw));
        return __builtin_bswap16(raw);
    }
    return readSlow16(addr & ~1U);
}

uint32_t UnicoBus::read32(uint32_t addr) {
    addr &= 0xFFFFFFU;
    if (addr + 3U < kRomSize) {
        uint32_t raw;
        std::memcpy(&raw, &m_rom[addr & ~1U], sizeof(raw));
        return __builtin_bswap32(raw);
    }
    if ((addr & 0xFF0000U) == 0xEF0000U && (addr & 0xFFFFU) <= 0xFFFCU) {
        uint32_t raw;
        std::memcpy(&raw, &m_workRam[(addr & 0xFFFFU) & ~1U], sizeof(raw));
        return __builtin_bswap32(raw);
    }
    const uint32_t hi = read16(addr);
    const uint32_t lo = read16(addr + 2U);
    return (hi << 16U) | lo;
}

void UnicoBus::write8(uint32_t addr, uint8_t val) {
    addr &= 0xFFFFFFU;
    if ((addr & 0xFF0000U) == 0xEF0000U) {
        m_workRam[addr & 0xFFFFU] = val;
        return;
    }
    writeSlow8(addr, val);
}

void UnicoBus::write16(uint32_t addr, uint16_t val) {
    addr &= 0xFFFFFFU;
    if ((addr & 0xFF0000U) == 0xEF0000U) {
        const uint16_t be = __builtin_bswap16(val);
        std::memcpy(&m_workRam[(addr & 0xFFFFU) & ~1U], &be, sizeof(be));
        return;
    }
    writeSlow16(addr & ~1U, val, 0xFFFFU);
}

void UnicoBus::write32(uint32_t addr, uint32_t val) {
    addr &= 0xFFFFFFU;
    if ((addr & 0xFF0000U) == 0xEF0000U && (addr & 0xFFFFU) <= 0xFFFCU) {
        const uint32_t be = __builtin_bswap32(val);
        std::memcpy(&m_workRam[(addr & 0xFFFFU) & ~1U], &be, sizeof(be));
        return;
    }
    write16(addr, static_cast<uint16_t>(val >> 16U));
    write16(addr + 2U, static_cast<uint16_t>(val & 0xFFFFU));
}

uint8_t UnicoBus::readSlow8(uint32_t addr) {
    if (addr == 0x800189U) {
        return m_audio.readOkiStatus();
    }
    if (addr == 0x80018CU) {
        return m_audio.readOplStatus();
    }
    if (addr >= 0x920000U && addr <= 0x923FFFU) {
        return m_auxRam[addr - 0x920000U];
    }

    const uint16_t w = readSlow16(addr & ~1U);
    return (addr & 1U) ? static_cast<uint8_t>(w & 0xFFU) : static_cast<uint8_t>(w >> 8U);
}

uint16_t UnicoBus::readSlow16(uint32_t addr) {
    // Puertos I/O Unico ($800000..$8001FF)
    if ((addr & 0xFFFE00U) == 0x800000U) {
        switch (addr) {
            case 0x800018U: return m_gun.encodeUnicoInputsWord();
            case 0x80001AU: return m_dsw1;
            case 0x80001CU: return m_dsw2;
            case 0x800170U: return m_gun.encodeUnicoGunP2Y_MSB(m_frameCount);
            case 0x800174U: return m_gun.encodeUnicoGunP2X_MSB(m_frameCount);
            case 0x800178U: return m_gun.encodeUnicoGunY_MSB(m_frameCount);
            case 0x80017CU: return m_gun.encodeUnicoGunX_MSB(m_frameCount);
            case 0x800188U: return static_cast<uint16_t>(0xFF00U | m_audio.readOkiStatus());
            case 0x80018CU: return static_cast<uint16_t>((static_cast<uint16_t>(m_audio.readOplStatus()) << 8U) | 0xFFU);
            default:
                if (addr >= 0x80010CU && addr <= 0x800120U) {
                    return m_video.readScroll16((addr - 0x80010CU) >> 1U);
                }
                return 0xFFFFU;
        }
    }

    // VRAM Tilemaps ($904000..$90FFFF)
    if (addr >= 0x904000U && addr <= 0x90FFFFU) {
        return m_video.readVram16((addr - 0x904000U) >> 1U);
    }
    // Aux RAM ($920000..$923FFF)
    if (addr >= 0x920000U && addr <= 0x923FFFU) {
        uint16_t raw;
        std::memcpy(&raw, &m_auxRam[addr - 0x920000U], sizeof(raw));
        return __builtin_bswap16(raw);
    }
    // Sprite RAM ($930000..$9307FF)
    if (addr >= 0x930000U && addr <= 0x9307FFU) {
        return m_video.readSpriteRam16((addr - 0x930000U) >> 1U);
    }
    // Palette RAM ($940000..$947FFF)
    if (addr >= 0x940000U && addr <= 0x947FFFU) {
        return m_video.readPalette16((addr - 0x940000U) >> 1U);
    }

    return 0xFFFFU;
}

void UnicoBus::writeSlow8(uint32_t addr, uint8_t val) {
    if (addr == 0x800189U) {
        m_audio.writeOkiCommand(val);
        return;
    }
    if (addr == 0x80018AU) {
        m_audio.writeOplData(val);
        return;
    }
    if (addr == 0x80018CU) {
        m_audio.writeOplAddress(val);
        return;
    }
    if (addr == 0x80018EU) {
        m_audio.writeOkiBank(val & 1U);
        return;
    }
    if (addr >= 0x920000U && addr <= 0x923FFFU) {
        m_auxRam[addr - 0x920000U] = val;
        return;
    }

    if (addr & 1U) {
        writeSlow16(addr & ~1U, static_cast<uint16_t>(val), 0x00FFU);
    } else {
        writeSlow16(addr & ~1U, static_cast<uint16_t>(val) << 8U, 0xFF00U);
    }
}

void UnicoBus::writeSlow16(uint32_t addr, uint16_t val, uint16_t memMask) {
    if ((addr & 0xFFFE00U) == 0x800000U) {
        if (addr == 0x8001E0U) {
            m68k_set_irq(0); // IRQ2 Acknowledge
            return;
        }
        if (addr == 0x800188U && (memMask & 0x00FFU)) {
            m_audio.writeOkiCommand(static_cast<uint8_t>(val & 0xFFU));
            return;
        }
        if (addr == 0x80018AU && (memMask & 0xFF00U)) {
            m_audio.writeOplData(static_cast<uint8_t>(val >> 8U));
            return;
        }
        if (addr == 0x80018CU && (memMask & 0xFF00U)) {
            m_audio.writeOplAddress(static_cast<uint8_t>(val >> 8U));
            return;
        }
        if (addr == 0x80018EU && (memMask & 0xFF00U)) {
            m_audio.writeOkiBank(static_cast<uint8_t>((val >> 8U) & 1U));
            return;
        }
        if (addr >= 0x80010CU && addr <= 0x800120U) {
            m_video.writeScroll16((addr - 0x80010CU) >> 1U, val, memMask);
            return;
        }
        return;
    }

    if (addr >= 0x904000U && addr <= 0x90FFFFU) {
        m_video.writeVram16((addr - 0x904000U) >> 1U, val, memMask);
        return;
    }
    if (addr >= 0x920000U && addr <= 0x923FFFU) {
        const uint32_t off = addr - 0x920000U;
        if (memMask & 0xFF00U) m_auxRam[off + 0U] = static_cast<uint8_t>(val >> 8U);
        if (memMask & 0x00FFU) m_auxRam[off + 1U] = static_cast<uint8_t>(val & 0xFFU);
        return;
    }
    if (addr >= 0x930000U && addr <= 0x9307FFU) {
        m_video.writeSpriteRam16((addr - 0x930000U) >> 1U, val, memMask);
        return;
    }
    if (addr >= 0x940000U && addr <= 0x947FFFU) {
        m_video.writePalette16((addr - 0x940000U) >> 1U, val, memMask);
        return;
    }
}

} // namespace zp
