#!/usr/bin/env python3
"""
Zero Point (1998, Unico Electronics) — Asset Extraction & Verification Pipeline
Target: Nintendo 3DS (devkitPro / citro2d / tex3ds / ndsp)

Reads `zeropnt.zip` (read-only), validates all 11 ROMs against MAME `unico.cpp`
(`zeropnt` set 1), and generates:
  1. `romfs/rom/cpu_68k.bin`   — 1 MB interleaved big-endian MC68000 program ROM.
  2. `assets_gen/gfx/*.png/.t3s` + `romfs/gfx/*.t3x`:
       - 8 sheets (1024x1024, GPU_A8, LZ11) for Sprites (32,768 tiles 16x16x8bpp)
       - 8 sheets (1024x1024, GPU_A8, LZ11) for Tilemaps (zpscrz06, 05, 07, 08)
       - `ui_hud.t3x` (RGBA8 atlas: crosshairs & touchpad reticle for citro2d)
  3. `romfs/snd/oki_rom.bin`   — 512 KB OKI MSM6295 ROM for 1:1 runtime banking
     + `assets_gen/snd_wav/bank{0,1}/*.wav` — decoded 16-bit PCM @ 7,576 Hz.
"""

from __future__ import annotations

import argparse
import os
import shutil
import struct
import subprocess
import sys
import time
import wave
import zipfile
from pathlib import Path

from PIL import Image, ImageDraw

# Exact MAME `unico.cpp` ROM_START( zeropnt ) table (size in bytes, CRC32)
EXPECTED_ROMS: dict[str, tuple[int, int]] = {
    "zero_2.bin":   (0x080000, 0x1E599509),
    "zero_3.bin":   (0x080000, 0x588AEEF7),
    "zero_1.bin":   (0x080000, 0xFD2384FA),
    "zpobjz01.bin": (0x200000, 0x1F2768A3),
    "zpobjz02.bin": (0x200000, 0xDE34F33A),
    "zpobjz03.bin": (0x200000, 0xD7A657F7),
    "zpobjz04.bin": (0x200000, 0x3AEC2F8D),
    "zpscrz06.bin": (0x200000, 0xE1E53CF0),  # Mapped FIRST (0x000000) in unico.cpp
    "zpscrz05.bin": (0x200000, 0x0D7D4850),  # Mapped SECOND (0x200000) in unico.cpp
    "zpscrz07.bin": (0x200000, 0xBB178F32),
    "zpscrz08.bin": (0x200000, 0x672F02E5),
}

SPRITE_ROMS = ["zpobjz01.bin", "zpobjz02.bin", "zpobjz03.bin", "zpobjz04.bin"]
TILE_ROMS   = ["zpscrz06.bin", "zpscrz05.bin", "zpscrz07.bin", "zpscrz08.bin"]

# Exact OKI MSM6295 4-bit ADPCM tables (49 steps, 12-bit signed DAC)
OKI_INDEX_SHIFT = (-1, -1, -1, -1, 2, 4, 6, 8)
OKI_STEP_SIZE = (
    16, 17, 19, 21, 23, 25, 28, 31, 34, 37,
    41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253,
    279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
    724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552,
)
OKI_SAMPLE_RATE = 7576  # 1,000,000 Hz / 132 (PIN7_HIGH) = 7575.76 Hz


def find_tex3ds(explicit: str | None) -> str | None:
    if explicit:
        return explicit if os.path.isfile(explicit) else None
    found = shutil.which("tex3ds")
    if found:
        return found
    for candidate in (
        r"C:\devkitPro\tools\bin\tex3ds.exe",
        "/opt/devkitpro/tools/bin/tex3ds",
    ):
        if os.path.isfile(candidate):
            return candidate
    return None


def validate_zip(zf: zipfile.ZipFile) -> None:
    entries = {info.filename: info for info in zf.infolist()}
    missing = [name for name in EXPECTED_ROMS if name not in entries]
    if missing:
        raise RuntimeError(f"Faltan archivos en zeropnt.zip: {', '.join(missing)}")

    for name, (exp_size, exp_crc) in EXPECTED_ROMS.items():
        info = entries[name]
        if info.file_size != exp_size:
            raise RuntimeError(
                f"{name}: tamaño {info.file_size} != esperado {exp_size}"
            )
        if info.CRC != exp_crc:
            raise RuntimeError(
                f"{name}: CRC32 {info.CRC:08x} != esperado {exp_crc:08x}"
            )
    print(f"[OK] Validados los {len(EXPECTED_ROMS)} archivos y sus CRC32 en zeropnt.zip.")


def extract_cpu_rom(zf: zipfile.ZipFile, out_path: Path) -> None:
    r2 = zf.read("zero_2.bin")
    r3 = zf.read("zero_3.bin")
    prog = bytearray(len(r2) + len(r3))
    prog[0::2] = r2
    prog[1::2] = r3

    ssp, pc = struct.unpack(">II", prog[0:8])
    irq2 = struct.unpack(">I", prog[0x68:0x6C])[0]
    if ssp != 0x00EF0000 or pc != 0x000108 or irq2 != 0x000252:
        raise RuntimeError(
            f"Vectores 68000 inesperados: SSP={ssp:08X} PC={pc:08X} IRQ2={irq2:08X}"
        )

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(prog)
    print(
        f"[OK] CPU 68000 intercalada -> {out_path} ({len(prog):,} bytes; "
        f"SSP={ssp:08X}, PC={pc:08X}, IRQ2={irq2:06X})"
    )


def build_bitplane_luts() -> tuple[list[int], ...]:
    """
    Precompute 8 lookup tables mapping raw inverted ROM byte -> 64-bit little-endian
    packed 8-pixel row where bit `p` of pixel `x` (0..7) comes from bit `7-x` of
    `(raw_byte ^ 0xFF)`.
    """
    luts: list[list[int]] = []
    for bit_pos in range(8):
        lut = [0] * 256
        bit_val = 1 << bit_pos
        for raw in range(256):
            inv = raw ^ 0xFF
            acc = 0
            for x in range(8):
                if inv & (0x80 >> x):
                    acc |= bit_val << (x * 8)
            lut[raw] = acc
        luts.append(lut)
    return tuple(luts)


def decode_gfx_sheets(
    zf: zipfile.ZipFile,
    rom_names: list[str],
    prefix: str,
    out_gfx_dir: Path,
    luts: tuple[list[int], ...],
) -> list[Path]:
    """
    Decodes 32,768 16x16x8bpp tiles from 4 x 2MB ROMs (unico.cpp layout_16x16x8,
    ROMREGION_INVERT) into 8 sheets of 1024x1024 (64x64 tiles per sheet).

    Each sheet is saved as RGBA PNG with R=G=B=A=palette_index so `tex3ds -f a8`
    reads the exact 8-bit palette index from Alpha with zero gamma/luma loss.
    """
    r0, r1, r2, r3 = (zf.read(name) for name in rom_names)
    lut0, lut1, lut2, lut3, lut4, lut5, lut6, lut7 = luts
    pack_q = struct.Struct("<Q").pack_into

    out_gfx_dir.mkdir(parents=True, exist_ok=True)
    t3s_files: list[Path] = []

    tiles_per_sheet = 64 * 64  # 4,096 tiles = 1024x1024 px
    num_sheets = 32768 // tiles_per_sheet  # 8 sheets

    for sheet_idx in range(num_sheets):
        sheet_pixels = bytearray(1024 * 1024)
        base_tile = sheet_idx * tiles_per_sheet

        for local_t in range(tiles_per_sheet):
            t = base_tile + local_t
            rom_off = t * 64
            ty = (local_t >> 6) * 16
            tx = (local_t & 63) * 16

            for y in range(16):
                row_off = rom_off + y * 4
                dst_off = (ty + y) * 1024 + tx

                # Left 8 pixels (x = 0..7): bytes +0 (bit 2r) and +1 (bit 2r+1)
                p_left = (
                    lut0[r0[row_off]]
                    | lut1[r0[row_off + 1]]
                    | lut2[r1[row_off]]
                    | lut3[r1[row_off + 1]]
                    | lut4[r2[row_off]]
                    | lut5[r2[row_off + 1]]
                    | lut6[r3[row_off]]
                    | lut7[r3[row_off + 1]]
                )
                pack_q(sheet_pixels, dst_off, p_left)

                # Right 8 pixels (x = 8..15): bytes +2 (bit 2r) and +3 (bit 2r+1)
                row_off2 = row_off + 2
                p_right = (
                    lut0[r0[row_off2]]
                    | lut1[r0[row_off2 + 1]]
                    | lut2[r1[row_off2]]
                    | lut3[r1[row_off2 + 1]]
                    | lut4[r2[row_off2]]
                    | lut5[r2[row_off2 + 1]]
                    | lut6[r3[row_off2]]
                    | lut7[r3[row_off2 + 1]]
                )
                pack_q(sheet_pixels, dst_off + 8, p_right)

        png_name = f"{prefix}_{sheet_idx:02d}.png"
        t3s_name = f"{prefix}_{sheet_idx:02d}.t3s"
        png_path = out_gfx_dir / png_name
        t3s_path = out_gfx_dir / t3s_name

        # Build RGBA image with R=G=B=A=index (fast via Pillow merge of single L band)
        gray = Image.frombytes("L", (1024, 1024), bytes(sheet_pixels))
        rgba = Image.merge("RGBA", (gray, gray, gray, gray))
        rgba.save(png_path, format="PNG", compress_level=1)

        t3s_path.write_text(f"-f a8 -z lz11\n{png_name}\n", encoding="utf-8")
        t3s_files.append(t3s_path)

    print(
        f"[OK] Decodificadas {num_sheets} hojas 1024x1024 para '{prefix}' "
        f"(32,768 tiles 16x16x8bpp) -> {out_gfx_dir}"
    )
    return t3s_files


def generate_ui_hud_assets(out_gfx_dir: Path) -> Path:
    """
    Generates native RGBA8 UI sprites for citro2d (`ui_hud.t3x`):
      - ui_crosshair_p1.png (32x32): High-contrast arcade aiming reticle
      - ui_crosshair_hit.png (32x32): Fire-flash reticle
      - ui_touch_dot.png (16x16): Bottom-screen touchpad feedback marker
    """
    out_gfx_dir.mkdir(parents=True, exist_ok=True)

    # 1) Main P1 crosshair (32x32)
    img1 = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
    d1 = ImageDraw.Draw(img1)
    # Black outer outline for contrast on bright scenes
    d1.ellipse((4, 4, 27, 27), outline=(0, 0, 0, 230), width=3)
    d1.line((15, 0, 15, 11), fill=(0, 0, 0, 230), width=3)
    d1.line((15, 20, 15, 31), fill=(0, 0, 0, 230), width=3)
    d1.line((0, 15, 11, 15), fill=(0, 0, 0, 230), width=3)
    d1.line((20, 15, 31, 15), fill=(0, 0, 0, 230), width=3)
    # Bright cyan/white reticle + red center dot
    d1.ellipse((5, 5, 26, 26), outline=(0, 245, 255, 255), width=1)
    d1.line((15, 1, 15, 10), fill=(255, 255, 255, 255), width=1)
    d1.line((15, 21, 15, 30), fill=(255, 255, 255, 255), width=1)
    d1.line((1, 15, 10, 15), fill=(255, 255, 255, 255), width=1)
    d1.line((21, 15, 30, 15), fill=(255, 255, 255, 255), width=1)
    d1.rectangle((14, 14, 16, 16), fill=(255, 48, 48, 255))
    img1.save(out_gfx_dir / "ui_crosshair_p1.png")

    # 2) Fire flash crosshair (32x32)
    img2 = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
    d2 = ImageDraw.Draw(img2)
    d2.ellipse((2, 2, 29, 29), outline=(255, 220, 0, 255), width=2)
    d2.line((15, 0, 15, 11), fill=(255, 80, 30, 255), width=2)
    d2.line((15, 20, 15, 31), fill=(255, 80, 30, 255), width=2)
    d2.line((0, 15, 11, 15), fill=(255, 80, 30, 255), width=2)
    d2.line((20, 15, 31, 15), fill=(255, 80, 30, 255), width=2)
    d2.ellipse((12, 12, 19, 19), fill=(255, 255, 255, 255))
    img2.save(out_gfx_dir / "ui_crosshair_hit.png")

    # 3) Touchpad marker (16x16)
    img3 = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    d3 = ImageDraw.Draw(img3)
    d3.ellipse((1, 1, 14, 14), outline=(0, 220, 255, 220), width=2)
    d3.ellipse((6, 6, 9, 9), fill=(255, 255, 255, 255))
    img3.save(out_gfx_dir / "ui_touch_dot.png")

    t3s_path = out_gfx_dir / "ui_hud.t3s"
    t3s_path.write_text(
        "--atlas -f rgba8 -z auto\n"
        "ui_crosshair_p1.png\n"
        "ui_crosshair_hit.png\n"
        "ui_touch_dot.png\n",
        encoding="utf-8",
    )
    print(f"[OK] Generados sprites UI/HUD -> {t3s_path}")
    return t3s_path


def compile_t3x(tex3ds_bin: str, t3s_files: list[Path], out_romfs_gfx: Path) -> None:
    out_romfs_gfx.mkdir(parents=True, exist_ok=True)
    total_bytes = 0
    for t3s in t3s_files:
        out_t3x = out_romfs_gfx / f"{t3s.stem}.t3x"
        res = subprocess.run(
            [tex3ds_bin, "-i", str(t3s), "-o", str(out_t3x)],
            cwd=str(t3s.parent),
            capture_output=True,
            text=True,
        )
        if res.returncode != 0:
            raise RuntimeError(
                f"tex3ds falló en {t3s.name}:\nSTDOUT: {res.stdout}\nSTDERR: {res.stderr}"
            )
        total_bytes += out_t3x.stat().st_size
    print(
        f"[OK] Compilados {len(t3s_files)} archivos .t3x en {out_romfs_gfx} "
        f"(total: {total_bytes / (1024 * 1024):.2f} MB)"
    )


def decompress_t3x_stream(blob: bytes) -> bytes:
    """
    Minimal LZ11 / uncompressed decoder matching libctru / tex3ds compression header
    to verify bit-exact round-trip of `-f a8` textures.
    """
    ctype = blob[0]
    if ctype & 0x80:
        uncomp_size = struct.unpack_from("<I", blob, 1)[0]
        pos = 8
        ctype &= 0x7F
    else:
        uncomp_size = blob[1] | (blob[2] << 8) | (blob[3] << 16)
        pos = 4

    if ctype == 0x00:
        return blob[pos : pos + uncomp_size]
    if ctype != 0x11:
        raise RuntimeError(f"Tipo de compresión t3x no soportado en test: 0x{ctype:02X}")

    out = bytearray()
    n = len(blob)
    while len(out) < uncomp_size and pos < n:
        flags = blob[pos]
        pos += 1
        for bit in range(8):
            if len(out) >= uncomp_size or pos >= n:
                break
            if not (flags & (0x80 >> bit)):
                out.append(blob[pos])
                pos += 1
            else:
                b1 = blob[pos]
                pos += 1
                ind = b1 >> 4
                if ind == 0:
                    b2, b3 = blob[pos], blob[pos + 1]
                    pos += 2
                    length = (((b1 & 0x0F) << 4) | (b2 >> 4)) + 0x11
                    disp = (((b2 & 0x0F) << 8) | b3) + 1
                elif ind == 1:
                    b2, b3, b4 = blob[pos], blob[pos + 1], blob[pos + 2]
                    pos += 3
                    length = (
                        ((b1 & 0x0F) << 12) | (b2 << 4) | (b3 >> 4)
                    ) + 0x111
                    disp = (((b3 & 0x0F) << 8) | b4) + 1
                else:
                    b2 = blob[pos]
                    pos += 1
                    length = ind + 1
                    disp = (((b1 & 0x0F) << 8) | b2) + 1
                start = len(out) - disp
                for i in range(length):
                    out.append(out[start + i])
    return bytes(out)


def verify_t3x_a8_bit_exact(tex3ds_bin: str, scratch_dir: Path) -> None:
    """
    Verifies that `tex3ds -f a8 -z lz11` preserves all 256 byte values (0x00..0xFF)
    bit-for-bit without any gamma or luma conversion, and checks PICA200 8x8 Morton order.
    """
    scratch_dir.mkdir(parents=True, exist_ok=True)
    png_path = scratch_dir / "_verify_a8.png"
    t3s_path = scratch_dir / "_verify_a8.t3s"
    t3x_path = scratch_dir / "_verify_a8.t3x"

    # 16x16 ramp containing all 256 values 0..255
    ramp = bytes(range(256))
    gray = Image.frombytes("L", (16, 16), ramp)
    rgba = Image.merge("RGBA", (gray, gray, gray, gray))
    rgba.save(png_path)
    t3s_path.write_text("-f a8 -z lz11\n_verify_a8.png\n", encoding="utf-8")

    res = subprocess.run(
        [tex3ds_bin, "-i", str(t3s_path), "-o", str(t3x_path)],
        cwd=str(scratch_dir),
        capture_output=True,
        text=True,
    )
    if res.returncode != 0:
        raise RuntimeError(f"Verificación tex3ds falló: {res.stderr}")

    t3x_bytes = t3x_path.read_bytes()
    # t3x v2 header: u16 numSubtex, u8 dims, u8 type (GPU_A8 = 0x08), u8 mipmaps,
    # followed by numSubtex * 12 bytes, then compression header + compressed pixels.
    num_subtex = struct.unpack_from("<H", t3x_bytes, 0)[0]
    tex_type = t3x_bytes[3]
    hdr_size = 5 + num_subtex * 12
    pixels = decompress_t3x_stream(t3x_bytes[hdr_size:])

    if len(pixels) != 256:
        raise RuntimeError(f"Tamaño descomprimido inesperado: {len(pixels)} != 256")

    # Verify exact PICA200 8x8 Morton order AND bit-exact preservation of 0x00..0xFF
    morton_lut = [
        ((x & 1) | ((x & 2) << 1) | ((x & 4) << 2))
        | (((y & 1) << 1) | ((y & 2) << 2) | ((y & 4) << 3))
        for y in range(8)
        for x in range(8)
    ]
    for y in range(16):
        for x in range(16):
            expected = y * 16 + x
            block_idx = (y >> 3) * 2 + (x >> 3)
            in_block = morton_lut[(y & 7) * 8 + (x & 7)]
            actual = pixels[block_idx * 64 + in_block]
            if actual != expected:
                raise RuntimeError(
                    f"Mismatch en ({x},{y}): esperado 0x{expected:02X}, obtenido 0x{actual:02X}"
                )

    # Clean up temporary verification files
    for p in (png_path, t3s_path, t3x_path):
        p.unlink(missing_ok=True)
    print(
        f"[OK] Verificación bit-exacta `tex3ds -f a8`: 256/256 valores (0x00..0xFF) "
        f"en orden Morton 8x8 exacto (header={hdr_size} B, GPU_A8=0x{tex_type:02X})."
    )


def decode_oki_adpcm(data: bytes, start: int, stop: int) -> bytes:
    """Decodes OKI MSM6295 4-bit ADPCM nibbles into signed 16-bit LE PCM."""
    signal = 0  # 12-bit signed range [-2048, +2047]
    step_idx = 0
    pcm = bytearray()
    pack_h = struct.Struct("<h").pack_into

    num_samples = (stop - start + 1) * 2
    pcm = bytearray(num_samples * 2)
    out_pos = 0

    for addr in range(start, stop + 1):
        b = data[addr]
        for nib in ((b >> 4) & 0x0F, b & 0x0F):
            step = OKI_STEP_SIZE[step_idx]
            diff = step >> 3
            if nib & 1:
                diff += step >> 2
            if nib & 2:
                diff += step >> 1
            if nib & 4:
                diff += step
            if nib & 8:
                signal -= diff
            else:
                signal += diff

            if signal > 2047:
                signal = 2047
            elif signal < -2048:
                signal = -2048

            step_idx += OKI_INDEX_SHIFT[nib & 7]
            if step_idx < 0:
                step_idx = 0
            elif step_idx > 48:
                step_idx = 48

            # Scale 12-bit signed to 16-bit signed PCM
            pack_h(pcm, out_pos, signal << 4)
            out_pos += 2

    return bytes(pcm[:out_pos])


def extract_oki_audio(
    zf: zipfile.ZipFile, out_romfs_snd: Path, out_wav_dir: Path, write_wavs: bool
) -> None:
    oki_raw = zf.read("zero_1.bin")
    out_romfs_snd.mkdir(parents=True, exist_ok=True)
    oki_bin_path = out_romfs_snd / "oki_rom.bin"
    oki_bin_path.write_bytes(oki_raw)
    print(f"[OK] ROM OKI MSM6295 -> {oki_bin_path} ({len(oki_raw):,} bytes)")

    if not write_wavs:
        return

    # Effective 256 KB OKI address spaces per unico.cpp `oki_map`:
    #   0x00000..0x1FFFF: fixed (quarter 0 of zero_1.bin)
    #   0x20000..0x3FFFF: banked -> bank 0 = quarter 1 (0x20000..0x3FFFF)
    #                               bank 1 = quarter 2 (0x40000..0x5FFFF)
    bank0_mem = oki_raw[0x00000:0x20000] + oki_raw[0x20000:0x40000]
    bank1_mem = oki_raw[0x00000:0x20000] + oki_raw[0x40000:0x60000]

    for bank_id, mem in ((0, bank0_mem), (1, bank1_mem)):
        bdir = out_wav_dir / f"bank{bank_id}"
        bdir.mkdir(parents=True, exist_ok=True)
        exported = 0
        for idx in range(1, 128):
            e = mem[idx * 8 : idx * 8 + 8]
            start = (e[0] << 16) | (e[1] << 8) | e[2]
            stop = (e[3] << 16) | (e[4] << 8) | e[5]
            if not (start < stop and stop < 0x40000):
                continue
            # In bank 1, only export banked phrases (>= 0x20000) to avoid duplicating fixed bank 0 phrases
            if bank_id == 1 and start < 0x20000:
                continue

            pcm = decode_oki_adpcm(mem, start, stop)
            wav_path = bdir / f"phrase_{idx:03d}.wav"
            with wave.open(str(wav_path), "wb") as wf:
                wf.setnchannels(1)
                wf.setsampwidth(2)
                wf.setframerate(OKI_SAMPLE_RATE)
                wf.writeframes(pcm)
            exported += 1
        print(
            f"[OK] Decodificados {exported} samples OKI ADPCM -> {bdir} "
            f"(16-bit PCM @ {OKI_SAMPLE_RATE} Hz)"
        )


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Extrae y compila los assets de Zero Point (zeropnt.zip) para Nintendo 3DS."
    )
    repo_root = Path(__file__).resolve().parent.parent
    parser.add_argument("--rom", type=Path, default=repo_root / "zeropnt.zip")
    parser.add_argument("--out-assets", type=Path, default=repo_root / "assets_gen")
    parser.add_argument("--out-romfs", type=Path, default=repo_root / "romfs")
    parser.add_argument("--tex3ds", type=str, default=None)
    parser.add_argument("--skip-tex3ds", action="store_true")
    parser.add_argument("--skip-wav", action="store_true")
    args = parser.parse_args()

    if not args.rom.is_file():
        print(f"[ERROR] No se encontró el ROM: {args.rom}", file=sys.stderr)
        return 1

    t0 = time.perf_counter()
    with zipfile.ZipFile(args.rom, "r") as zf:
        validate_zip(zf)
        extract_cpu_rom(zf, args.out_romfs / "rom" / "cpu_68k.bin")

        luts = build_bitplane_luts()
        gfx_dir = args.out_assets / "gfx"
        t3s_files: list[Path] = []
        t3s_files.extend(decode_gfx_sheets(zf, SPRITE_ROMS, "sprites", gfx_dir, luts))
        t3s_files.extend(decode_gfx_sheets(zf, TILE_ROMS, "tiles", gfx_dir, luts))
        t3s_files.append(generate_ui_hud_assets(gfx_dir))

        extract_oki_audio(
            zf,
            args.out_romfs / "snd",
            args.out_assets / "snd_wav",
            write_wavs=not args.skip_wav,
        )

    if not args.skip_tex3ds:
        tex3ds_bin = find_tex3ds(args.tex3ds)
        if not tex3ds_bin:
            print(
                "[WARN] No se encontró tex3ds; se omitió la compilación a .t3x.",
                file=sys.stderr,
            )
            return 1
        verify_t3x_a8_bit_exact(tex3ds_bin, args.out_assets / "gfx")
        compile_t3x(tex3ds_bin, t3s_files, args.out_romfs / "gfx")

    elapsed = time.perf_counter() - t0
    print(f"\n[DONE] Extracción completa en {elapsed:.2f} s.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
