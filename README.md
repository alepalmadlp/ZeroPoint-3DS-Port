# Zero Point (1998, Unico) — Nintendo 3DS Native 1:1 Port

Port nativo 1:1 del arcade de pistola de luz **Zero Point** (1998, Unico Electronics) para **Nintendo 3DS** (Old 3DS y New 3DS), compilable a `.3dsx` y `.cia` con `devkitPro`, `citro2d` y `ndsp`.

> **Aviso legal:** Este repositorio **no incluye** ninguna ROM ni archivo gráfico o de audio con derechos de autor. Para compilarlo debés aportar tu propia copia original del set de MAME `zeropnt.zip`.

---

## Características
- **CPU Motorola 68000 @ 16 MHz (1:1):** Núcleo Musashi v3.4 con fast-path de memoria y sincronización exacta de VBlank (`IRQ2` a 60 Hz).
- **Video acelerado por GPU (`citro2d`):** Composición offscreen `384×224` a 60 FPS con 3 capas de tilemaps, 4 prioridades de sprites y caché LRU dinámica de 8,192 tiles `RGBA5551` sobre hojas `GPU_A8` en `romfs:/`.
- **Audio nativo (`ndsp`):** Síntesis FM **YM3812 (OPL2)** vía `ymfm` + **OKI MSM6295** ADPCM de 4 voces (con banking real `128 KB fijos + 128 KB conmutados`) mezclados en hilo dedicado de audio.
- **Pistola de luz adaptada a 3DS (intercambiable en vivo con `SELECT`):**
  1. **Modo 1 — Táctil Directo (por defecto):** Juego en pantalla inferior (`320×240` completo o `320×187` letterbox 12:7 con `X`) para disparar tocando directo con el stylus.
  2. **Modo 2 — Pixel-Perfect (`1:1`):** Renderizado exacto `384×224` centrado en pantalla superior (`400×240`) con mira visible, usando la pantalla inferior como touchpad absoluto.
- **Persistencia de High Scores:** Guardado automático con CRC32 en `sdmc:/3ds/zeropoint/hiscore.dat`.

---

## Requisitos de Compilación
1. **[devkitPro / devkitARM](https://devkitpro.org/)** con `libctru`, `citro2d`, `citro3d`, `tex3ds` y `3dstools` (`DEVKITPRO` y `DEVKITARM` configurados).
2. **Python 3** con **Pillow** (`pip install pillow`) — usado para extraer assets del ROM, generar banner/ícono y descargar los núcleos Musashi/`ymfm`.
3. **Solo para `make cia`:** `bannertool` y `makerom` disponibles en `PATH`, `$(DEVKITPRO)/tools/bin/` o `./tools/bin/`.
4. **Tu archivo `zeropnt.zip`** (*Zero Point (set 1)* de MAME, 11 archivos verificados por CRC32):
   - Programa 68000: `zero_2.bin` (`1e599509`), `zero_3.bin` (`588aeef7`)
   - Audio OKI6295: `zero_1.bin` (`fd2384fa`)
   - Sprites: `zpobjz01.bin` (`1f2768a3`), `zpobjz02.bin` (`de34f33a`), `zpobjz03.bin` (`d7a657f7`), `zpobjz04.bin` (`3aec2f8d`)
   - Tilemaps: `zpscrz05.bin` (`0d7d4850`), `zpscrz06.bin` (`e1e53cf0`), `zpscrz07.bin` (`bb178f32`), `zpscrz08.bin` (`672f02e5`)

---

## Cómo Compilar

1. Cloná este repositorio y colocá tu `zeropnt.zip` en la carpeta raíz del proyecto.
2. Ejecutá:

```bash
# Compilar .3dsx (descarga núcleos y extrae assets automáticamente en el primer build)
make -j4

# Compilar .cia instalable (con ícono, banner y jingle propios)
make cia
```

Otros targets útiles:
- `make extract` — regenera `romfs/` y `assets_gen/` desde `zeropnt.zip`.
- `make clean` — limpia `build/` y binarios sin borrar `romfs/`.
- `make clean-assets` — limpia todo incluyendo `assets_gen/` y `romfs/`.

---

## Controles en Nintendo 3DS

| Botón / Entrada | Función |
| :--- | :--- |
| **`Y`** | Insert Coin (1P) |
| **`START`** | 1P Start |
| **`SELECT`** | Alternar en vivo entre **Modo 1 (Táctil Directo)** y **Modo 2 (Pixel-Perfect)** |
| **Stylus (Modo 1)** | Apuntar y disparar tocando directo sobre la pantalla inferior |
| **`X` (Modo 1)** | Alternar pantalla completa `320×240` / Letterbox 12:7 `320×187` |
| **Stylus / Circle Pad / D-Pad (Modo 2)** | Mover la mira en la pantalla superior (`384×224` 1:1) |
| **`L` / `R` / `A` / `B`** | Disparar |
| **`START + SELECT` (mantener ~1.25 s)** | Guardar High Scores y salir |

---

## Arquitectura
Podés consultar los detalles técnicos de memoria, caché de tiles `GPU_A8` → `RGBA5551`, mapa del bus 68000 y audio en [ARCHITECTURE.md](ARCHITECTURE.md).
