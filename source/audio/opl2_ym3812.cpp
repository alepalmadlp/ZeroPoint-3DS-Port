#include "opl2_ym3812.hpp"

namespace zp {

Opl2Ym3812::Opl2Ym3812()
    : m_intf()
    , m_chip(m_intf) {
    reset();
}

void Opl2Ym3812::reset() {
    m_chip.reset();
    m_core0Addr    = 0;
    m_reg02        = 0;
    m_reg03        = 0;
    m_reg04        = 0;
    m_statusFlags  = 0;
    m_timerACycles = 0;
    m_timerBCycles = 0;
}

void Opl2Ym3812::onCore0WriteAddress(uint8_t addr) {
    m_core0Addr = addr;
}

void Opl2Ym3812::onCore0WriteData(uint8_t data) {
    switch (m_core0Addr) {
        case 0x02:
            m_reg02 = data;
            break;
        case 0x03:
            m_reg03 = data;
            break;
        case 0x04:
            if (data & 0x80U) {
                // Bit 7: reset IRQ y banderas de overflow
                m_statusFlags = 0;
            } else {
                const uint8_t prev = m_reg04;
                m_reg04 = data;
                if ((data & 0x01U) && !(prev & 0x01U)) {
                    m_timerACycles = (256 - static_cast<int32_t>(m_reg02)) * 1280;
                }
                if ((data & 0x02U) && !(prev & 0x02U)) {
                    m_timerBCycles = (256 - static_cast<int32_t>(m_reg03)) * 5120;
                }
                if (data & 0x40U) {
                    m_statusFlags &= static_cast<uint8_t>(~0x40U);
                }
                if (data & 0x20U) {
                    m_statusFlags &= static_cast<uint8_t>(~0x20U);
                }
                if ((m_statusFlags & 0x60U) == 0) {
                    m_statusFlags &= static_cast<uint8_t>(~0x80U);
                }
            }
            break;
        default:
            break;
    }
}

void Opl2Ym3812::advanceTimersOnCore0(uint32_t m68kCycles) {
    if (m_reg04 & 0x01U) {
        m_timerACycles -= static_cast<int32_t>(m68kCycles);
        if (m_timerACycles <= 0) {
            const int32_t period = (256 - static_cast<int32_t>(m_reg02)) * 1280;
            m_timerACycles += (period > 0) ? period : 1280;
            if (!(m_reg04 & 0x40U)) {
                m_statusFlags |= 0xC0U; // IRQ + Timer 1 overflow
            }
        }
    }

    if (m_reg04 & 0x02U) {
        m_timerBCycles -= static_cast<int32_t>(m68kCycles);
        if (m_timerBCycles <= 0) {
            const int32_t period = (256 - static_cast<int32_t>(m_reg03)) * 5120;
            m_timerBCycles += (period > 0) ? period : 5120;
            if (!(m_reg04 & 0x20U)) {
                m_statusFlags |= 0xA0U; // IRQ + Timer 2 overflow
            }
        }
    }
}

void Opl2Ym3812::applyAddressOnAudioThread(uint8_t addr) {
    m_chip.write_address(addr);
}

void Opl2Ym3812::applyDataOnAudioThread(uint8_t data) {
    m_chip.write_data(data);
}

int32_t Opl2Ym3812::generateSample24858() {
    ymfm::ym3812::output_data out[2];
    m_chip.generate(out, 2);
    return (out[0].data[0] + out[1].data[0]) >> 1;
}

} // namespace zp
