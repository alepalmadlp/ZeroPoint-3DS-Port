#include "lightgun_3ds.hpp"
#include <cmath>

namespace zp {

void Lightgun3DS::init() {
    m_mode           = DisplayMode::TouchDirect;
    m_aspect         = BottomAspect::Full320x240;
    m_gunX           = kArcadeWidth / 2;
    m_gunY           = kArcadeHeight / 2;
    m_subGunX        = static_cast<float>(m_gunX);
    m_subGunY        = static_cast<float>(m_gunY);
    m_touching       = false;
    m_touchPx        = 160;
    m_touchPy        = 120;
    m_triggerPulse   = 0;
    m_coinPulse      = 0;
    m_startHeld      = false;
    m_justFired      = false;
    m_shotCount      = 0;
    m_coinCount      = 0;
    m_exitHoldFrames = 0;
}

BottomViewport Lightgun3DS::bottomViewport() const {
    if (m_mode == DisplayMode::TouchDirect && m_aspect == BottomAspect::Letterbox320x187) {
        // 384:224 = 12:7 -> 320 x 186.67 -> 320 x 187 centrado en 240 ((240 - 187) / 2 = 26)
        return { 0.0f, 26.0f, 320.0f, 187.0f };
    }
    return { 0.0f, 0.0f, 320.0f, 240.0f };
}

void Lightgun3DS::mapTouchToArcade(int px, int py) {
    m_touchPx = clampInt(px, 0, 319);
    m_touchPy = clampInt(py, 0, 239);

    if (m_mode == DisplayMode::TouchDirect && m_aspect == BottomAspect::Letterbox320x187) {
        const int relY = clampInt(m_touchPy - 26, 0, 186);
        m_gunX = clampInt((m_touchPx * kArcadeWidth) / 320, 0, kArcadeWidth - 1);
        m_gunY = clampInt((relY * kArcadeHeight) / 187, 0, kArcadeHeight - 1);
    } else {
        m_gunX = clampInt((m_touchPx * kArcadeWidth) / 320, 0, kArcadeWidth - 1);
        m_gunY = clampInt((m_touchPy * kArcadeHeight) / 240, 0, kArcadeHeight - 1);
    }
    m_subGunX = static_cast<float>(m_gunX);
    m_subGunY = static_cast<float>(m_gunY);
}

void Lightgun3DS::firePulse() {
    m_triggerPulse = kTriggerPulseFrames;
    m_justFired    = true;
    ++m_shotCount;
}

void Lightgun3DS::update(uint32_t kDown, uint32_t kHeld, const touchPosition& touch, const circlePosition& cpad) {
    m_justFired = false;

    if (m_triggerPulse > 0) {
        --m_triggerPulse;
    }
    if (m_coinPulse > 0) {
        --m_coinPulse;
    }

    // Combo de salida limpia al Homebrew Launcher (START + SELECT sostenidos ~1.25s)
    if ((kHeld & KEY_START) && (kHeld & KEY_SELECT)) {
        ++m_exitHoldFrames;
        m_startHeld = false;
        return;
    }
    m_exitHoldFrames = 0;

    // Cambio en vivo entre Modo 1 (Táctil Directo) y Modo 2 (Pixel-Perfect) con SELECT (sin START)
    if ((kDown & KEY_SELECT) && !(kHeld & KEY_START)) {
        m_mode = (m_mode == DisplayMode::TouchDirect)
                     ? DisplayMode::PixelPerfect
                     : DisplayMode::TouchDirect;
    }

    // En Modo 1, X alterna entre pantalla completa (320x240) y Letterbox 12:7 (320x187)
    if ((kDown & KEY_X) && m_mode == DisplayMode::TouchDirect) {
        m_aspect = (m_aspect == BottomAspect::Full320x240)
                       ? BottomAspect::Letterbox320x187
                       : BottomAspect::Full320x240;
    }

    // Moneda (Y) y 1P Start (START)
    if (kDown & KEY_Y) {
        m_coinPulse = kCoinPulseFrames;
        ++m_coinCount;
    }
    m_startHeld = (kHeld & KEY_START) != 0;

    m_touching = (kHeld & KEY_TOUCH) != 0;
    if (m_touching) {
        mapTouchToArcade(touch.px, touch.py);
    } else if (m_mode == DisplayMode::PixelPerfect) {
        // Fallback suave con Circle Pad / D-Pad en Modo Pixel-Perfect cuando no se toca el touchpad
        float dx = 0.0f;
        float dy = 0.0f;
        if (std::abs(cpad.dx) > 18) dx += (cpad.dx / 156.0f) * 4.5f;
        if (std::abs(cpad.dy) > 18) dy -= (cpad.dy / 156.0f) * 4.5f;
        if (kHeld & KEY_DRIGHT) dx += 3.5f;
        if (kHeld & KEY_DLEFT)  dx -= 3.5f;
        if (kHeld & KEY_DDOWN)  dy += 3.5f;
        if (kHeld & KEY_DUP)    dy -= 3.5f;

        if (dx != 0.0f || dy != 0.0f) {
            m_subGunX = std::fmax(0.0f, std::fmin(static_cast<float>(kArcadeWidth - 1), m_subGunX + dx));
            m_subGunY = std::fmax(0.0f, std::fmin(static_cast<float>(kArcadeHeight - 1), m_subGunY + dy));
            m_gunX = clampInt(static_cast<int>(m_subGunX + 0.5f), 0, kArcadeWidth - 1);
            m_gunY = clampInt(static_cast<int>(m_subGunY + 0.5f), 0, kArcadeHeight - 1);
        }
    }

    // Lógica de disparo por modo:
    //  - Modo 1 (Táctil Directo): flanco KEY_TOUCH down (o botones L/R/A)
    //  - Modo 2 (Pixel-Perfect):  flanco L / R / A / B mientras se apunta con touchpad/stick
    if (m_mode == DisplayMode::TouchDirect) {
        if (kDown & (KEY_TOUCH | KEY_L | KEY_R | KEY_A)) {
            firePulse();
        }
    } else {
        if (kDown & (KEY_L | KEY_R | KEY_A | KEY_B)) {
            firePulse();
        }
    }
}

uint16_t Lightgun3DS::encodeUnicoInputsWord() const {
    // unico.cpp INPUTS ($800018.w):
    //   Byte bajo ($800019): IP_ACTIVE_HIGH -> bit 0 COIN1, bit 4 START1
    //   Byte alto ($800018): IP_ACTIVE_LOW  -> bit 8 P1 BUTTON1 (Trigger), reposo = 0xFF00
    uint16_t word = 0xFF00;
    if (m_coinPulse > 0) {
        word |= 0x0001;
    }
    if (m_startHeld) {
        word |= 0x0010;
    }
    if (m_triggerPulse > 0) {
        word &= static_cast<uint16_t>(~0x0100);
    }
    return word;
}

uint16_t Lightgun3DS::encodeUnicoGunX_MSB(uint32_t frameNumber) const {
    // Inversa exacta de la LUT de pistola en ROM 0x0009A8 (0x2D..0xFF -> 0..343, 0x00..0x17 -> 344..383)
    const int x = clampInt(m_gunX, 0, kArcadeWidth - 1);
    const int hwX = (0x2D + (x * 234 + 191) / 383) & 0xFF;
    return static_cast<uint16_t>(((hwX ^ (frameNumber & 1U)) & 0xFFU) << 8U);
}

uint16_t Lightgun3DS::encodeUnicoGunY_MSB(uint32_t frameNumber) const {
    // Inversa exacta de ROM 0x00051E..0x000532 (D1 = raw_y - 0x17 + 6 = raw_y - 0x11)
    const int y = clampInt(m_gunY, 0, kArcadeHeight - 1);
    const int hwY = clampInt(y + 0x11, 0x11, 0xF0);
    return static_cast<uint16_t>(((hwY ^ (frameNumber & 1U)) & 0xFFU) << 8U);
}

uint16_t Lightgun3DS::encodeUnicoGunP2X_MSB(uint32_t frameNumber) const {
    return static_cast<uint16_t>(((0xA1U ^ (frameNumber & 1U)) & 0xFFU) << 8U);
}

uint16_t Lightgun3DS::encodeUnicoGunP2Y_MSB(uint32_t frameNumber) const {
    return static_cast<uint16_t>(((0x81U ^ (frameNumber & 1U)) & 0xFFU) << 8U);
}

} // namespace zp
