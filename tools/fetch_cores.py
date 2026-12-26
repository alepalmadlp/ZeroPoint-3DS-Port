#!/usr/bin/env python3
"""
Downloads pre-generated Musashi v3.4 (MC68000) and ymfm (YM3812 / OPL2) sources
so ZeroPoint-3DS-Port compiles cleanly with devkitARM without needing a host C compiler.
"""

from __future__ import annotations

import sys
import urllib.request
from pathlib import Path

MUSASHI_BASE = "https://raw.githubusercontent.com/libretro/mame2003-plus-libretro/master/src/cpu/m68000"
MUSASHI_FILES = [
    "m68k.h",
    "m68kcpu.h",
    "m68kcpu.c",
    "m68kops.h",
    "m68kops.c",
    "m68kopac.c",
    "m68kopdm.c",
    "m68kopnz.c",
]

YMFM_BASE = "https://raw.githubusercontent.com/aaronsgiles/ymfm/main/src"
YMFM_FILES = [
    "ymfm.h",
    "ymfm_fm.h",
    "ymfm_fm.ipp",
    "ymfm_opl.h",
    "ymfm_opl.cpp",
    "ymfm_adpcm.h",
    "ymfm_adpcm.cpp",
    "ymfm_pcm.h",
    "ymfm_pcm.cpp",
]


def download_group(base_url: str, files: list[str], dest_dir: Path, label: str) -> None:
    dest_dir.mkdir(parents=True, exist_ok=True)
    total_bytes = 0
    for fname in files:
        out_path = dest_dir / fname
        url = f"{base_url}/{fname}"
        req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
        with urllib.request.urlopen(req, timeout=30) as resp:
            data = resp.read()
        if not data:
            raise RuntimeError(f"Archivo vacío descargado desde {url}")
        out_path.write_bytes(data)
        total_bytes += len(data)
    print(f"[OK] {label}: {len(files)} archivos ({total_bytes:,} bytes) -> {dest_dir}")


def main() -> int:
    repo_root = Path(__file__).resolve().parent.parent
    download_group(MUSASHI_BASE, MUSASHI_FILES, repo_root / "source" / "cpu" / "musashi", "Musashi v3.4")
    download_group(YMFM_BASE, YMFM_FILES, repo_root / "source" / "audio" / "ymfm", "ymfm (YM3812)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
