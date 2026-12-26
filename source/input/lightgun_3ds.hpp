#pragma once

#include <3ds.h>
#include <cstdint>

namespace zp {

enum class DisplayMode : uint8_t {
    TouchDirect = 0,   // Modo 1 (defecto): Juego en pantalla inferior táctil
    PixelPerfect = 1,  // Modo 2: 1:1 (384x224) en pantalla superior + touchpad abajo
};

enum class BottomAspect : uint8_t {
    Full320x240 = 0,      // Estirado completo 320x240
    Letterbox320x187 = 1, // Relación 12:7 exacta (320x187 centrado en Y=26)
};

struct BottomViewport {
    float x;
    float y;
    float w;
    float h;
};

class Lightgun3DS {
public:
    static constexpr int kArcadeWidth  = 384;
    static constexpr int kArcadeHeight = 224;
    // Duración mínima del pulso activo-bajo en $800018 bit 8 (>= 3 VBlanks del 68000)
    static constexpr int kTriggerPulseFrames = 3;
    static constexpr int kCoinPulseFrames    = 4;

    void init();
    void update(uint32_t kDown, uint32_t kHeld, const touchPosition& touch, const circlePosition& cpad);

    DisplayMode mode() const { return m_mode; }
    BottomAspect aspect() const { return m_aspect; }
    BottomViewport bottomViewport() const;

    int gunX() const { return m_gunX; }
    int gunY() const { return m_gunY; }
    bool isTouching() const { return m_touching; }
    int touchPx() const { return m_touchPx; }
    int touchPy() const { return m_touchPy; }

    bool triggerActive() const { return m_triggerPulse > 0; }
    bool justFired() const { return m_justFired; }
    uint32_t shotCount() const { return m_shotCount; }
    uint32_t coinCount() const { return m_coinCount; }
    bool exitRequested() const { return m_exitHoldFrames >= 75; } // START+SELECT ~1.25s

    // Codificación hardware 1:1 para unico.cpp (zeropnt_state) + LUT 0x09A8 del ROM
    uint16_t encodeUnicoInputsWord() const;
    uint16_t encodeUnicoGunX_MSB(uint32_t frameNumber) const;
    uint16_t encodeUnicoGunY_MSB(uint32_t frameNumber) const;
    uint16_t encodeUnicoGunP2X_MSB(uint32_t frameNumber) const;
    uint16_t encodeUnicoGunP2Y_MSB(uint32_t frameNumber) const;

private:
    static int clampInt(int v, int lo, int hi) {
        return v < lo ? lo : (v > hi ? hi : v);
    }
    void mapTouchToArcade(int px, int py);
    void firePulse();

    DisplayMode  m_mode           = DisplayMode::TouchDirect;
    BottomAspect m_aspect         = BottomAspect::Full320x240;
    int          m_gunX           = kArcadeWidth / 2;
    int          m_gunY           = kArcadeHeight / 2;
    float        m_subGunX        = kArcadeWidth * 0.5f;
    float        m_subGunY        = kArcadeHeight * 0.5f;

    bool         m_touching       = false;
    int          m_touchPx        = 160;
    int          m_touchPy        = 120;

    int          m_triggerPulse   = 0;
    int          m_coinPulse      = 0;
    bool         m_startHeld      = false;
    bool         m_justFired      = false;
    uint32_t     m_shotCount      = 0;
    uint32_t     m_coinCount      = 0;
    int          m_exitHoldFrames = 0;
};

} // namespace zp
