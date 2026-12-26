#include "audio/audio_ndsp.hpp"
#include "core/hiscore.hpp"
#include "core/unico_bus.hpp"
#include "input/lightgun_3ds.hpp"
#include "video/unico_video.hpp"

#include <3ds.h>
#include <citro2d.h>
#include <cstdio>
#include <new>

// Configurar stack principal de 64 KB (para .3dsx y .cia) y limitar Linear RAM a 12 MB
// dejando ~52 MB en Old 3DS (~96 MB en New 3DS) al heap estándar.
extern "C" {
u32 __stacksize__           = 64U * 1024U;
u32 __ctru_linear_heap_size = 12U * 1024U * 1024U;
}

namespace {

void showFatalErrorScreen(const char* msg) {
    consoleInit(GFX_TOP, nullptr);
    std::printf("\x1b[2;2H[Zero Point 3DS - Error de Inicializacion]\n\n");
    std::printf(" %s\n\n", msg);
    std::printf(" Verifica haber ejecutado `make extract` antes de compilar.\n");
    std::printf(" Presiona START para salir.\n");

    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) {
            break;
        }
        gspWaitForVBlank();
    }
}

} // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    // Activar 804 MHz + caché L2 en New 3DS (no-op seguro en Old 3DS)
    osSetSpeedupEnable(true);

    gfxInitDefault();
    if (R_FAILED(romfsInit())) {
        showFatalErrorScreen("Fallo romfsInit(): no se pudo montar romfs:/");
        gfxExit();
        return 1;
    }

    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2)) {
        showFatalErrorScreen("Fallo C3D_Init()");
        romfsExit();
        gfxExit();
        return 1;
    }

    if (!C2D_Init(8192)) {
        showFatalErrorScreen("Fallo C2D_Init()");
        C3D_Fini();
        romfsExit();
        gfxExit();
        return 1;
    }
    C2D_Prepare();

    zp::Lightgun3DS gun{};
    gun.init();

    // Alocar subsistemas pesados en heap (NUNCA en el stack de main())
    zp::UnicoVideo* video = new (std::nothrow) zp::UnicoVideo();
    if (!video || !video->init()) {
        delete video;
        C2D_Fini();
        C3D_Fini();
        showFatalErrorScreen("Fallo UnicoVideo::init(): faltan texturas .t3x en romfs:/gfx/");
        romfsExit();
        gfxExit();
        return 1;
    }

    zp::AudioNdsp* audio = new (std::nothrow) zp::AudioNdsp();
    if (!audio || !audio->init()) {
        delete audio;
        video->shutdown();
        delete video;
        C2D_Fini();
        C3D_Fini();
        showFatalErrorScreen("Fallo AudioNdsp::init()");
        romfsExit();
        gfxExit();
        return 1;
    }

    zp::UnicoBus* bus = new (std::nothrow) zp::UnicoBus(*video, gun, *audio);
    if (!bus || !bus->init("romfs:/rom/cpu_68k.bin")) {
        delete bus;
        audio->shutdown();
        delete audio;
        video->shutdown();
        delete video;
        C2D_Fini();
        C3D_Fini();
        showFatalErrorScreen("Fallo UnicoBus::init(): falta romfs:/rom/cpu_68k.bin");
        romfsExit();
        gfxExit();
        return 1;
    }

    zp::HiscoreManager hiscore{};
    hiscore.init();

    uint32_t frameCount  = 0;
    uint64_t lastTick    = svcGetSystemTick();
    float    fpsEstimate = 60.0f;

    while (aptMainLoop()) {
        hidScanInput();
        const uint32_t kDown = hidKeysDown();
        const uint32_t kHeld = hidKeysHeld();

        touchPosition touch{};
        hidTouchRead(&touch);

        circlePosition cpad{};
        hidCircleRead(&cpad);

        gun.update(kDown, kHeld, touch, cpad);
        if (gun.exitRequested()) {
            break;
        }

        // Ejecutar 1 frame completo del MC68000 @ 16 MHz (266,667 ciclos + VBlank IRQ2)
        bus->runFrame();
        hiscore.tick(bus->workRam(), frameCount);

        // Componer y presentar en 3DS a 60 FPS
        video->renderFrame(gun, frameCount, fpsEstimate, audio->isDspActive(), hiscore.isLoadedOrSaved());

        ++frameCount;
        if ((frameCount & 15U) == 0U) {
            const uint64_t nowTick = svcGetSystemTick();
            const double elapsedSec = static_cast<double>(nowTick - lastTick) / static_cast<double>(SYSCLOCK_ARM11);
            if (elapsedSec > 0.0001) {
                fpsEstimate = static_cast<float>(16.0 / elapsedSec);
            }
            lastTick = nowTick;
        }
    }

    hiscore.flushOnExit(bus->workRam());
    audio->shutdown();
    bus->shutdown();
    video->shutdown();

    delete bus;
    delete audio;
    delete video;

    C2D_Fini();
    C3D_Fini();
    romfsExit();
    gfxExit();
    return 0;
}
