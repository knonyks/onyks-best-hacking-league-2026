#!/usr/bin/env python3
"""Converts the 1-bit PBM screens from gen_screens into PNG figures (3x enlarged, e-paper look).

    python3 to_png.py <folder with .pbm> <output folder>
"""
import sys
from pathlib import Path

from PIL import Image, ImageOps

SCALE = 3
PAPER = (236, 234, 226)   # e-paper background
INK = (30, 30, 30)


def main():
    src = Path(sys.argv[1] if len(sys.argv) > 1 else "pbm")
    dst = Path(sys.argv[2] if len(sys.argv) > 2 else ".")
    dst.mkdir(parents=True, exist_ok=True)
    for f in sorted(src.glob("*.pbm")):
        im = Image.open(f).convert("L")
        im = im.resize((im.width * SCALE, im.height * SCALE), Image.NEAREST)
        im = ImageOps.colorize(im, black=INK, white=PAPER)
        im = ImageOps.expand(im, border=6, fill=(120, 120, 120))
        out = dst / f"screen_{f.stem}.png"
        im.save(out, optimize=True)
        print(out)


if __name__ == "__main__":
    main()
