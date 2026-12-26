#!/usr/bin/env python3
"""
Generates 3DS SMDH / CIA banner & icon assets in `meta/`:
  - meta/icon.png          (48x48 RGBA)
  - meta/banner.png        (256x128 RGBA)
  - meta/banner_jingle.wav (1.4s 16-bit stereo PCM @ 22050 Hz for bannertool)
"""

from __future__ import annotations

import math
import struct
import wave
from pathlib import Path
from PIL import Image, ImageDraw


def make_icon(path: Path) -> None:
    img = Image.new("RGBA", (48, 48), (12, 18, 36, 255))
    d = ImageDraw.Draw(img)

    # Border frame
    d.rectangle((0, 0, 47, 47), outline=(0, 210, 255, 255), width=2)
    d.rectangle((3, 3, 44, 44), outline=(25, 55, 95, 255), width=1)

    # Crosshair ring & ticks
    d.ellipse((8, 8, 39, 39), outline=(255, 60, 60, 255), width=2)
    d.ellipse((15, 15, 32, 32), outline=(0, 240, 255, 220), width=1)
    d.line((23, 4, 23, 13), fill=(255, 230, 60, 255), width=2)
    d.line((23, 34, 23, 43), fill=(255, 230, 60, 255), width=2)
    d.line((4, 23, 13, 23), fill=(255, 230, 60, 255), width=2)
    d.line((34, 23, 43, 23), fill=(255, 230, 60, 255), width=2)
    d.rectangle((22, 22, 25, 25), fill=(255, 255, 255, 255))

    path.parent.mkdir(parents=True, exist_ok=True)
    img.save(path, format="PNG")


def make_banner(path: Path) -> None:
    img = Image.new("RGBA", (256, 128), (10, 15, 30, 255))
    d = ImageDraw.Draw(img)

    # Subtle scanline background gradient
    for y in range(128):
        shade = 10 + (y * 18) // 128
        line_col = (shade, shade + 6, shade + 24, 255) if (y & 1) == 0 else (8, 12, 24, 255)
        d.line((0, y, 255, y), fill=line_col)

    # Outer arcade bezel
    d.rectangle((2, 2, 253, 125), outline=(0, 215, 255, 255), width=2)
    d.rectangle((6, 6, 249, 121), outline=(255, 70, 50, 220), width=1)

    # Target graphic on the left
    cx, cy = 54, 64
    for r, col in ((36, (255, 65, 55, 255)), (24, (0, 230, 255, 255)), (12, (255, 220, 40, 255))):
        d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=col, width=2)
    d.line((cx, cy - 44, cx, cy + 44), fill=(255, 255, 255, 210), width=2)
    d.line((cx - 44, cy, cx + 44, cy), fill=(255, 255, 255, 210), width=2)
    d.ellipse((cx - 4, cy - 4, cx + 4, cy + 4), fill=(255, 50, 50, 255))

    # Block pixel title "ZERO POINT" (clean geometric vector letters)
    def draw_block_text(text: str, x0: int, y0: int, scale: int, color: tuple[int, int, int, int]) -> None:
        glyphs = {
            "Z": ["11111", "00010", "00100", "01000", "11111"],
            "E": ["11111", "10000", "11110", "10000", "11111"],
            "R": ["11110", "10001", "11110", "10010", "10001"],
            "O": ["01110", "10001", "10001", "10001", "01110"],
            "P": ["11110", "10001", "11110", "10000", "10000"],
            "I": ["111", "010", "010", "010", "111"],
            "N": ["10001", "11001", "10101", "10011", "10001"],
            "T": ["11111", "00100", "00100", "00100", "00100"],
            "1": ["010", "110", "010", "010", "111"],
            "9": ["01110", "10001", "01111", "00001", "01110"],
            "8": ["01110", "10001", "01110", "10001", "01110"],
            "3": ["11110", "00001", "01110", "00001", "11110"],
            "D": ["11110", "10001", "10001", "10001", "11110"],
            "S": ["01111", "10000", "01110", "00001", "11110"],
            " ": ["000", "000", "000", "000", "000"],
            "-": ["000", "000", "111", "000", "000"],
        }
        cx_pos = x0
        for ch in text:
            pat = glyphs.get(ch, glyphs[" "])
            w = len(pat[0])
            for ry, row in enumerate(pat):
                for rx, bit in enumerate(row):
                    if bit == "1":
                        px = cx_pos + rx * scale
                        py = y0 + ry * scale
                        d.rectangle((px, py, px + scale - 1, py + scale - 1), fill=color)
            cx_pos += (w + 1) * scale

    # Drop shadow + bright arcade header
    draw_block_text("ZERO", 110, 28, 5, (0, 0, 0, 220))
    draw_block_text("ZERO", 108, 26, 5, (255, 225, 50, 255))
    draw_block_text("POINT", 110, 58, 5, (0, 0, 0, 220))
    draw_block_text("POINT", 108, 56, 5, (0, 235, 255, 255))
    draw_block_text("1998 - 3DS", 110, 94, 2, (210, 225, 255, 255))

    path.parent.mkdir(parents=True, exist_ok=True)
    img.save(path, format="PNG")


def make_jingle_wav(path: Path) -> None:
    """Generates a crisp 1.25-second arcade FM-style boot arpeggio WAV (<= 3s limit)."""
    rate = 22050
    duration = 1.25
    total_frames = int(rate * duration)
    notes = [
        (0.00, 0.16, 523.25),   # C5
        (0.16, 0.32, 659.25),   # E5
        (0.32, 0.48, 783.99),   # G5
        (0.48, 1.15, 1046.50),  # C6 chord sustain
    ]

    buf = bytearray(total_frames * 4)
    pack_hh = struct.Struct("<hh").pack_into
    for i in range(total_frames):
        t = i / rate
        sample = 0.0
        for t0, t1, freq in notes:
            if t0 <= t <= t1:
                dt = t - t0
                env = math.exp(-dt * 5.0) * min(1.0, dt * 120.0)
                mod = 1.4 * env * math.sin(2.0 * math.pi * (freq * 2.0) * dt)
                sig = math.sin(2.0 * math.pi * freq * dt + mod)
                if freq > 900.0:
                    sig += 0.5 * math.sin(2.0 * math.pi * (freq * 0.5) * dt)
                sample += sig * env * 0.45

        val = max(-32000, min(32000, int(sample * 32767.0)))
        pack_hh(buf, i * 4, val, val)

    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        wf.writeframes(buf)


def main() -> None:
    meta_dir = Path(__file__).resolve().parent.parent / "meta"
    make_icon(meta_dir / "icon.png")
    make_banner(meta_dir / "banner.png")
    make_jingle_wav(meta_dir / "banner_jingle.wav")
    print(f"[OK] Generados icon.png, banner.png y banner_jingle.wav en {meta_dir}")


if __name__ == "__main__":
    main()
