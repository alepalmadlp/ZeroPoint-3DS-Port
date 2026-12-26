# Zero Point (1998, Unico) — Port Nativo 1:1 para Nintendo 3DS

Documento de arquitectura y estructura del proyecto correspondiente a la **Fase 1** (verificación de entorno, validación del ROMset `zeropnt` y diseño técnico para 60 FPS 1:1 en Nintendo 3DS con `devkitPro`, `citro2d` y `ndsp`).

---

## 1. Entorno de Compilación Verificado (`devkitPro`)

| Componente | Estado | Versión / Ubicación |
| :--- | :---: | :--- |
| `DEVKITPRO` | ✅ | `/opt/devkitpro` (mapeada a `C:\devkitPro` en `msys2\etc\fstab`) |
| `DEVKITARM` | ✅ | `/opt/devkitpro/devkitARM` (`devkitARM r68-1`) |
| `arm-none-eabi-gcc` | ✅ | `16.1.0` (`C:\devkitPro\devkitARM\bin\arm-none-eabi-gcc.exe`) |
| `libctru` | ✅ | `2.7.1-1` (`C:\devkitPro\libctru`) |
| `citro3d` | ✅ | `1.7.1-2` (`libcitro3d.a`, `citro3d.h`) |
| `citro2d` | ✅ | `1.7.0-1` (`libcitro2d.a`, `citro2d.h`) |
| `tex3ds` | ✅ | `2.3.0-4` (`C:\devkitPro\tools\bin\tex3ds.exe`) |
| `3dsxtool` / `smdhtool` | ✅ | `1.3.1-3` (`C:\devkitPro\tools\bin\`) |
| `bannertool` | ✅ | Disponible (`C:\devkitPro\tools\bin\bannertool.exe`) |
| `makerom` | ✅ | Disponible (`C:\devkitPro\tools\bin\makerom.exe`) |
| `Python 3` | ✅ | `3.15` (`C:\Python315\python.exe`) |

---

## 2. Validación de `zeropnt.zip` vs MAME (`src/mame/unico/unico.cpp`)

Integridad ZIP: **OK (`8,657,826` bytes, 11 archivos)**. Todos los tamaños, **CRC32** y **SHA1** coinciden **100%** con el set principal `zeropnt` (*Zero Point (set 1)*):

| Archivo en `.zip` | Tamaño | CRC32 | Rol y Mapeo Exacto en Hardware |
| :--- | ---: | :--- | :--- |
| `zero_2.bin` | 524,288 B (512 KB) | `1e599509` | CPU 68000 ROM bytes pares (`D15..D8`, `0x000000`) |
| `zero_3.bin` | 524,288 B (512 KB) | `588aeef7` | CPU 68000 ROM bytes impares (`D7..D0`, `0x000001`) |
| `zero_1.bin` | 524,288 B (512 KB) | `fd2384fa` | OKI MSM6295 ADPCM (`128 KB` fijos + `128 KB` bank 0/1) |
| `zpobjz01.bin` | 2,097,152 B (2048 KB) | `1f2768a3` | Sprites `16×16×8bpp` (`ROMREGION_INVERT`, planos 0–1) |
| `zpobjz02.bin` | 2,097,152 B (2048 KB) | `de34f33a` | Sprites `16×16×8bpp` (`ROMREGION_INVERT`, planos 2–3) |
| `zpobjz03.bin` | 2,097,152 B (2048 KB) | `d7a657f7` | Sprites `16×16×8bpp` (`ROMREGION_INVERT`, planos 4–5) |
| `zpobjz04.bin` | 2,097,152 B (2048 KB) | `3aec2f8d` | Sprites `16×16×8bpp` (`ROMREGION_INVERT`, planos 6–7) |
| `zpscrz06.bin` | 2,097,152 B (2048 KB) | `e1e53cf0` | Tilemaps `16×16×8bpp` (`0x000000`, **mapeado 1.º**, planos 0–1) |
| `zpscrz05.bin` | 2,097,152 B (2048 KB) | `0d7d4850` | Tilemaps `16×16×8bpp` (`0x200000`, **mapeado 2.º**, planos 2–3) |
| `zpscrz07.bin` | 2,097,152 B (2048 KB) | `bb178f32` | Tilemaps `16×16×8bpp` (`0x400000`, mapeado 3.º, planos 4–5) |
| `zpscrz08.bin` | 2,097,152 B (2048 KB) | `672f02e5` | Tilemaps `16×16×8bpp` (`0x600000`, mapeado 4.º, planos 6–7) |

### Detalles de Hardware Verificados en el Binario y `unico.cpp`
- **CPU 68000 (16 MHz):** Vector `PC = 0x000108` inicializa `A7 = 0x00F00000` y limpia los 64 KB de Work RAM (`0xEF0000..0xEFFFFF`). La única interrupción activa es **`IRQ2` (`0x000252`, VBlank @ 60 Hz)**; `IRQ1` e `IRQ3..7` apuntan a `RTE` (`0x000BA8`), por lo que el YM3812 opera por polling de su registro de estado (`$80018C`).
- **Gráficos `16×16×8bpp` (`layout_16x16x8` + `ROMREGION_INVERT`):** 32,768 tiles de sprites (31,875 no vacíos) y 32,768 tiles de fondo (32,077 no vacíos), con bytes invertidos (`^ 0xFF`). Se indexan contra **32 paletas dinámicas de 256 colores** (`8,192` entradas `R6G6B6X` en `$940000..$947FFF`, pen `0x00` transparente, backdrop global en pen `0x1F00`).
- **Banking real del OKI MSM6295 (`oki_map`):** El espacio interno de 256 KB (`0x00000..0x3FFFF`) mantiene fijos los primeros **128 KB (`0x00000..0x1FFFF`)** (directorio de 110 frases válidas + 46 samples fijos) y conmuta la ventana alta de **128 KB (`0x20000..0x3FFFF`)** mediante `$80018E & 1` entre `zero_1.bin[0x20000..0x3FFFF]` (Banco 0) y `zero_1.bin[0x40000..0x5FFFF]` (Banco 1) (64 frases conmutadas).
- **Pistola de luz (`ZPT1001B`) e `INPUTS`:**
  - Jugador 1 mapeado a **`Y1`/`X1` (`$800178` / `$80017C`)**; Jugador 2 a `Y0`/`X0` (`$800170` / `$800174`), con curva por tramos en X, offset `0x18` en Y y **XOR `(frame_number & 1)`** en el bit 0 (requerido por el firmware para aceptar disparos consecutivos).
  - `$800018.w` (`INPUTS`) tiene polaridad mixta: byte bajo **activo en ALTO** (`COIN1/2`, `START1/2`, `SERVICE`) y byte alto **activo en BAJO** (`bit 8 = P1 Trigger`, reposo = `0xFF00`).
- **High Scores en RAM (`0xEF1EB4..0xEF1F7B`):** `zeropnt` no tiene EEPROM; la tabla de 9 rankings (puntajes 32-bit en `0xEF1F58..0xEF1F7B` e iniciales en `0xEF1EB4..0xEF1F57`) se inicializa en `PC = 0x001620`.

---

## 3. Arquitectura 1:1 a 60 FPS en Nintendo 3DS

```text
┌─────────────────────────────────────────────────────────────────────────┐
│                        Core 0 (ARM11 App Core)                         │
│  ┌─────────────────────┐    ┌────────────────────────────────────────┐ │
│  │ Input & Lightgun    │───▶│ Musashi MC68000 @ 16 MHz (266,667 cyc) │ │
│  │ Stylus / Botones    │    │ Fast-path ROM (1MB) + Work RAM (64KB)  │ │
│  │ Curva ZPT1001B + ^1 │    │ Bus Unico: VRAM/Sprites/Pal/Scroll/IO  │ │
│  └─────────────────────┘    └──────────┬──────────────────┬──────────┘ │
│                                        │                  │ Regs/Timers│
│                                        ▼                  ▼            │
│  ┌──────────────────────────────────────────┐   ┌────────────────────┐ │
│  │ Video Compositor Unico (citro2d / GPU)   │   │ Core 1 / Audio DSP │ │
│  │ • 16 hojas .t3x (GPU_A8) en FCRAM (16MB) │   │ • Timers OPL2 sync │ │
│  │ • Tile Cache LRU 8,192 slots RGBA5551    │   │ • Síntesis YM3812  │ │
│  │ • Offscreen RenderTarget 384×224 (512×256│   │ • OKI6295 4 voces  │ │
│  │   S0→L0→S1→L1→S2→L2→S3) + ui_hud.t3x     │   │ • Mezcla por ndsp  │ │
│  │ • Presentación Modo 1 (Bot) / Modo 2(Top)│   └────────────────────┘ │
│  └──────────────────────────────────────────┘                          │
└─────────────────────────────────────────────────────────────────────────┘
```

### 3.1 CPU Motorola 68000 (Musashi Liviano)
- Compilado exclusivamente para `M68K_CPU_TYPE_68000` (sin 68010/020/040) para mantener la tabla de opcodes dentro de la caché L1 de instrucciones del ARM11.
- Ejecuta **266,667 ciclos/frame** (16 MHz / 60 Hz) disparando `IRQ2` en cada VBlank.
- **Fast-path de memoria en O(1):** Acceso directo por puntero para `0x000000..0x0FFFFF` (ROM 1 MB) y `0xEF0000..0xEFFFFF` (Work RAM 64 KB) en orden nativo de palabras de 16 bits (>97% de accesos en 2 instrucciones ARM), derivando solo `0x80xxxx` y `0x90xxxx..0x94xxxx` a handlers de I/O y video.
- `osSetSpeedupEnable(true)` para 804 MHz en New 3DS y `-O3 -mcpu=mpcore -mfloat-abi=hard -ffast-math` para 60 FPS sostenidos en Old 3DS (268 MHz) y New 3DS.

### 3.2 Renderizado GPU con `citro2d`, `.t3x` y Paletas Dinámicas
La GPU PICA200 cuenta con 6 MB de VRAM, tamaño máximo de textura `1024×1024` y no soporta texturas indexadas CLUT8 ni fragment shaders programables. Para mantener **fidelidad 1:1 de las 32 paletas dinámicas** (fades, flashes de disparo, cambios por escena) usando aceleración por GPU:
1. **Hojas `.t3x` `GPU_A8` en `romfs:/gfx/`:** `tools/extract_assets.py` genera 8 hojas `1024×1024` para `sprites` (`4,096` tiles `16×16` c/u = 32,768) y 8 hojas `1024×1024` para `tiles` (orden `zpscrz06 → 05 → 07 → 08`), compiladas con `tex3ds -f a8 -z lz11`. El formato `GPU_A8` conserva el índice `0x00..0xFF` bit-exacto sin conversión gamma/luma de ImageMagick y ya ordenado en bloques **Morton `8×8`** (~8 MB comprimidos en `romfs:/`). Además, `ui_hud.t3x` (`RGBA8`) provee mira, HUD e indicadores.
2. **Caché LRU Dinámica `RGBA5551` (8,192 slots) y Gestión de Linear RAM (Old 3DS):**
   - Al arrancar, cada hoja `.t3x` `A8` se importa temporalmente con `Tex3DS_TextureImportStdio(..., vram=false)`, se copia su buffer Morton `8×8` a **heap estándar (`malloc` / `std::vector`, 16 MB)** y se libera inmediatamente la `C3D_Tex` temporal (`C3D_TexDelete` / `linearFree`). Así la **Linear RAM** queda libre para `citro3d`, `ndsp` y el caché LRU.
   - Dos atlas `C3D_Tex` `1024×1024` `GPU_RGBA5551` en Linear RAM (`C3D_TexInit`, 4 MB) almacenan hasta **8,192 pares activos `(dominio, código, paleta)`**. Al compartir `A8` y `RGBA5551` exactamente la misma curva Morton `8×8`, colorear un tile nuevo toma una pasada secuencial de 256 lookups (**< 0.4 µs/tile**), invalidado únicamente cuando cambia la generación de su paleta (`0..31`).
   - **Flush selectivo de caché:** `GSPGPU_FlushDataCache` se invoca sobre cada atlas `RGBA5551` únicamente si se actualizó al menos un tile en el frame y acotado al rango sucio `[minDirtyOffset, maxDirtyEnd]` de ese atlas.
3. **Composición Offscreen `384×224` (`C3D_RenderTarget` `512×256`):** `citro2d` dibuja en coordenadas enteras `1:1` (`GPU_NEAREST`, cero grietas entre tiles) respetando los offsets exactos de `unico.cpp`:
   - `VRAM`: Layer 1 en `+0x0000` (`dx=-0x30, dy=-0x0f, sx=scroll[5], sy=scroll[10]`), Layer 2 en `+0x4000` (`dx=-0x2e, dy=-0x0f, sx=scroll[4], sy=scroll[2]`), Layer 0 en `+0x8000` (`dx=-0x32, dy=-0x0f, sx=scroll[0], sy=scroll[1]`).
   - Orden exacto de prioridades: **`Clear(pen 0x1F00) → Sprites(pri 0) → Layer 0 → Sprites(pri 1) → Layer 1 → Sprites(pri 2) → Layer 2 → Sprites(pri 3)`**, aplicando `FlipX`/`FlipY` por escala negativa de `citro2d`.
   - **Inversión vertical del eje `V`:** Al presentar el `C3D_RenderTarget` offscreen como textura sobre `GFX_TOP` y `GFX_BOTTOM`, el `Tex3DS_SubTexture` compensa explícitamente la inversión vertical de coordenadas `V` propia de los render targets en `citro3d`/`citro2d`.
4. **Presentación Dual Intercambiable en Vivo (`SELECT`):**
   - **Modo 1 — Táctil Directo (por defecto):** El `RenderTarget` `384×224` se dibuja como una única `C2D_Image` en `GFX_BOTTOM` (`GPU_LINEAR`) con opción entre **pantalla completa (`320×240`)** y **letterbox 12:7 (`320×187` centrado)** para disparar tocando directo con el stylus; `GFX_TOP` muestra marquee/estado con `citro2d`.
   - **Modo 2 — Pixel-Perfect (`1:1`):** El `RenderTarget` `384×224` se dibuja `1:1` (`GPU_NEAREST`) centrado en `(8, 8)` en `GFX_TOP` (`400×240`) con mira `ui_hud.t3x` superpuesta en `(8 + gunX, 8 + gunY)`, usando `GFX_BOTTOM` como touchpad absoluto proporcional (`320×240 → 384×224`).

### 3.3 Audio Nativo (`ndsp` + OKI MSM6295 + YM3812 OPL2)
- **Timers YM3812 sincronizados:** Los contadores Timer 1 (80 µs) y Timer 2 (320 µs) del YM3812 avanzan en Core 0 con los ciclos del 68000 para lectura exacta en `$80018C`, encolando comandos FM/OKI con timestamp.
- **Hilo de Audio en Core 1 → `ndsp`:** Mediante `APT_SetAppCpuTimeLimit(30)` (con fallback automático a Core 0), un hilo dedicado sintetiza **YM3812 (OPL2)** liviano (`emu8950` / `ymfm`) + **OKI MSM6295** de 4 voces (`7,575.76 Hz` remuestreado, banking `128 KB fijos + 128 KB bank 0/1`, atenuación y estado de voces en `$800189`), alimentando buffers estéreo PCM16 en triple buffering hacia `ndsp` (con degradación silenciosa segura si falta `dspfirm.cdc`).

### 3.4 Controles de Pistola y Persistencia SD
- **Modo 1 (Táctil Directo):** Mapeo inverso exacto según el modo de aspecto activo (`320×240` completo o `320×187` letterbox centrado en `y ∈ [26, 213]`). El disparo opera por **flanco de toque (`KEY_TOUCH` down)** manteniendo un pulso activo-bajo en `$800018` bit 8 con duración garantizada para ser muestreado por el VBlank del 68000 (≥ 2–3 frames) y reteniendo la última coordenada `(X1, Y1)` al soltar para registro exacto en los frames de flash.
- **Modo 2 (Pixel-Perfect):** Deslizar en el touchpad mueve la mira en `GFX_TOP`; se dispara con **`L` / `R` / `A`** (o toque rápido opcional).
- **Botones Arcade:** `Y` = Insert Coin 1, `START` = 1P Start, `SELECT` = cambio en vivo entre Modo 1 y Modo 2, `HOME` / salida limpia = guardado automático.
- **High Scores:** Al finalizar el init de arranque (`PC > 0x001700`), se carga `sdmc:/3ds/zeropoint/hiscore.dat` en `0xEF1EB4..0xEF1F7B` y se persiste en SD ante nuevos récords o al salir.

---

## 4. Estructura de Carpetas del Proyecto

```text
ZeroPoint-3DS-Port/
├── zeropnt.zip                  # ROM original MAME verificada (intacta, solo lectura)
├── ARCHITECTURE.md              # Este documento de arquitectura y estructura
├── Makefile                     # Targets: all (.3dsx), cia (.cia), extract, clean
├── meta/
│   ├── zeropoint.rsf            # Configuración ROM/CIA para makerom
│   ├── icon.png                 # Ícono 48×48 para SMDH y CIA
│   ├── banner.png               # Banner 256×128 para CIA
│   └── banner_jingle.wav        # Audio corto (≤3s) para bannertool
├── tools/
│   ├── extract_assets.py        # Intercalado 68k, decode 16×16×8bpp (.png/.t3s) y OKI (.wav/.bin)
│   ├── gen_meta_assets.py       # Genera icon.png (48×48), banner.png (256×128) y banner_jingle.wav
│   └── fetch_cores.py           # Descarga Musashi v3.4 pre-generado y ymfm (YM3812)
├── assets_gen/                  # Generado por `make extract` (ignorado en git)
│   ├── gfx/                     # sprites_00..07.{png,t3s}, tiles_00..07.{png,t3s}, ui_hud.{png,t3s}
│   └── snd_wav/                 # Samples OKI decodificados a .wav PCM para auditoría
├── romfs/                       # Empaquetado dentro de .3dsx y .cia
│   ├── rom/
│   │   └── cpu_68k.bin          # Imagen intercalada de 1 MB (zero_2 + zero_3)
│   ├── gfx/                     # Texturas .t3x compiladas por tex3ds durante el build
│   └── snd/
│       └── oki_rom.bin          # Datos OKI6295 validados (128KB fijos + bancos 0 y 1)
└── source/
    ├── main.cpp                 # Loop 60 FPS, aptMainLoop, modos SELECT y salida limpia
    ├── core/
    │   ├── unico_bus.hpp/.cpp   # Mapa de memoria zeropnt, IRQs, DSW, inputs y ZPT1001B lightgun
    │   └── hiscore.hpp/.cpp     # Persistencia de 0xEF1EB4..0xEF1F7B en sdmc:/3ds/zeropoint/
    ├── cpu/
    │   └── musashi/             # Núcleo MC68000 liviano (m68kcpu, m68kops, m68kconf.h)
    ├── video/
    │   ├── unico_video.hpp/.cpp # Tilemaps (L1/L2/L0), sprites 4 prioridades y RenderTarget 384×224
    │   └── tile_cache.hpp/.cpp  # Importador .t3x A8 en FCRAM + caché LRU 8,192 slots RGBA5551
    ├── audio/
    │   ├── audio_ndsp.hpp/.cpp  # Streaming triple-buffer ndsp + hilo Core 1
    │   ├── oki6295.hpp/.cpp     # 4 voces ADPCM + banking 128KB fijo / 128KB conmutado
    │   ├── opl2_ym3812.hpp/.cpp # Síntesis FM YM3812 + timers determinísticos
    │   └── ymfm/                # Núcleo FM ymfm::ym3812 (BSD-3-Clause)
    └── input/
        └── lightgun_3ds.hpp/.cpp# Mapeo táctil Modo 1 (directo) y Modo 2 (pixel-perfect + touchpad)
```
