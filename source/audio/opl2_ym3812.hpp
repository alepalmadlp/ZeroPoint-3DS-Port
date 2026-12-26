#pragma once

#include "ymfm/ymfm_opl.h"
#include <cstdint>

namespace zp {

class Opl2Ym3812 {
public:
    static constexpr uint32_t kInputClockHz = 3579545; // 14.318181 MHz / 4
    static constexpr uint32_t kOutputRateHz = 24858;   // 49,715.90 Hz / 2

    Opl2Ym3812();

    void reset();

    // Sombra determinística sin locks en Core 0 para $80018C status_r y timers
    void onCore0WriteAddress(uint8_t addr);
    void onCore0WriteData(uint8_t data);
    void advanceTimersOnCore0(uint32_t m68kCycles);
    uint8_t readStatusOnCore0() const { return m_statusFlags; }

    // Síntesis real ymfm::ym3812 en hilo de audio
    void applyAddressOnAudioThread(uint8_t addr);
    void applyDataOnAudioThread(uint8_t data);
    int32_t generateSample24858();

private:
    class Interface : public ymfm::ymfm_interface {
    public:
        ~Interface() override = default;
    };

    Interface    m_intf{};
    ymfm::ym3812 m_chip;

    // Estado de timers en Core 0 (68000 @ 16 MHz: Timer A = 80 us = 1280 cyc, Timer B = 320 us = 5120 cyc)
    uint8_t  m_core0Addr    = 0;
    uint8_t  m_reg02        = 0;
    uint8_t  m_reg03        = 0;
    uint8_t  m_reg04        = 0;
    uint8_t  m_statusFlags  = 0;
    int32_t  m_timerACycles = 0;
    int32_t  m_timerBCycles = 0;
};

} // namespace zp
