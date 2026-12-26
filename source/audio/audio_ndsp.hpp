#pragma once

#include "oki6295.hpp"
#include "opl2_ym3812.hpp"

#include <3ds.h>
#include <atomic>
#include <cstdint>

namespace zp {

class AudioNdsp {
public:
    static constexpr uint32_t kSampleRate     = 24858;
    static constexpr uint32_t kNumBuffers     = 4;
    static constexpr uint32_t kBufferFrames   = 512; // ~20.6 ms por buffer
    static constexpr uint32_t kCmdQueueSize   = 4096; // Potencia de 2

    bool init();
    void shutdown();

    bool isDspActive() const { return m_dspReady; }

    // API llamada desde Core 0 (bus 68000)
    uint8_t readOkiStatus() const { return m_oki.readStatus(); }
    void writeOkiCommand(uint8_t data);
    void writeOkiBank(uint8_t bank);

    uint8_t readOplStatus() const { return m_opl.readStatusOnCore0(); }
    void writeOplAddress(uint8_t addr);
    void writeOplData(uint8_t data);
    void advanceOplTimers(uint32_t m68kCycles) { m_opl.advanceTimersOnCore0(m68kCycles); }

private:
    enum class CmdType : uint8_t {
        OplAddr = 0,
        OplData = 1,
        OkiCmd  = 2,
        OkiBank = 3,
    };

    struct AudioCmd {
        CmdType type;
        uint8_t value;
    };

    void enqueueCmd(CmdType type, uint8_t value);
    void drainCommands();
    void fillBuffer(int16_t* dstStereo, uint32_t frames);

    static void ndspCallback(void* userData);
    static void audioThreadEntry(void* arg);
    void audioThreadLoop();

    Oki6295    m_oki{};
    Opl2Ym3812 m_opl{};

    // Cola lock-free SPSC (Core 0 productor -> hilo de audio consumidor)
    AudioCmd              m_cmdQueue[kCmdQueueSize]{};
    std::atomic<uint32_t> m_cmdHead{0};
    std::atomic<uint32_t> m_cmdTail{0};

    // Estado de remuestreo 16.16 para OKI6295 (7575.76 Hz -> 24858 Hz)
    uint32_t m_okiPhase = 0;
    int32_t  m_okiPrev  = 0;
    int32_t  m_okiCurr  = 0;

    // Recursos ndsp e hilo dedicado
    bool        m_dspReady    = false;
    std::atomic<bool> m_running{false};
    LightEvent  m_audioEvent{};
    Thread      m_thread      = nullptr;
    int16_t*    m_pcmPool     = nullptr;
    ndspWaveBuf m_waveBufs[kNumBuffers]{};
};

} // namespace zp
