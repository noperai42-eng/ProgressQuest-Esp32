#!/usr/bin/env python3
"""Pack Magic 8-Ball PNG assets into zlib-compressed RGB565 / RGB565A8 blobs."""

from __future__ import annotations

import sys
import zlib
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "device" / "main" / "embed_m8"

ASSETS = (
    ("sphere", "sphere.png", False),
    ("window", "window.png", False),
    ("disc8", "disc8.png", True),
    ("disc8_roast", "disc8_roast.png", True),
    ("spec", "spec.png", True),
    ("tri_blue", "tri_blue.png", True),
    ("tri_purple", "tri_purple.png", True),
    ("tri_gold", "tri_gold.png", True),
    ("tri_red", "tri_red.png", True),
    ("tri_skill", "tri_skill.png", True),
    *((f"die_{i:02d}", f"die/die_{i:02d}.png", True) for i in range(16)),
)


def rgb565(r: int, g: int, b: int) -> int:
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def pack_565(im: Image.Image) -> tuple[bytes, int, int]:
    im = im.convert("RGB")
    w, h = im.size
    src = im.tobytes()
    color = bytearray(w * h * 2)
    for i in range(w * h):
        r, g, b = src[i * 3 : i * 3 + 3]
        c = rgb565(r, g, b)
        color[i * 2] = c & 0xFF
        color[i * 2 + 1] = c >> 8
    return bytes(color), w, h


def pack_565a8(im: Image.Image) -> tuple[bytes, int, int]:
    im = im.convert("RGBA")
    w, h = im.size
    src = im.tobytes()
    color = bytearray(w * h * 2)
    alpha = bytearray(w * h)
    for i in range(w * h):
        r, g, b, a = src[i * 4 : i * 4 + 4]
        c = rgb565(r, g, b)
        color[i * 2] = c & 0xFF
        color[i * 2 + 1] = c >> 8
        alpha[i] = a
    return bytes(color) + bytes(alpha), w, h


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: pack-magic8-art.py <path-to-magic-8-ball/assets>")
        return 1
    src_dir = Path(sys.argv[1])
    OUT.mkdir(parents=True, exist_ok=True)

    tot_raw = 0
    tot_z = 0
    for key, rel, has_alpha in ASSETS:
        im = Image.open(src_dir / rel)
        raw, w, h = pack_565a8(im) if has_alpha else pack_565(im)
        comp = zlib.compress(raw, level=9)
        out_path = OUT / f"m8_{key}.imgz"
        out_path.write_bytes(comp)
        tot_raw += len(raw)
        tot_z += len(comp)
        print(f"  m8_{key:12s} {w:3d}x{h:3d} {'565A8' if has_alpha else '565  '} "
              f"raw={len(raw):7d}  z={len(comp):6d} ({len(comp)/1024:5.1f} KB)")

    print(f"TOTAL raw={tot_raw/1024:.1f} KB  zlib={tot_z/1024:.1f} KB ({tot_z/1024/1024:.2f} MB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
