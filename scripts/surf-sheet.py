#!/usr/bin/env python3
"""The surfaces pc-run.ps1 -SurfDumpAt wrote (logs/pc-shots/<Name>/surf/*.ppm) as PNGs and one contact sheet per
dump, labelled with each surface's address, size and how much of it is not black.

    python scripts/surf-sheet.py logs/pc-shots/pc5/surf
"""
import glob
import os
import re
import sys

from PIL import Image, ImageDraw

d = sys.argv[1]
dumps = {}
for p in sorted(glob.glob(os.path.join(d, "f*_surf_*.ppm"))):
    m = re.match(r"f(\d+)_surf_(\d+)_([0-9A-F]+)_(\d+)x(\d+)\.ppm", os.path.basename(p))
    if m:
        dumps.setdefault(int(m.group(1)), []).append((int(m.group(2)), m.group(3), p))
for frame, surfs in sorted(dumps.items()):
    tiles = []
    for slot, off, p in surfs:
        im = Image.open(p).convert("RGB")
        px = im.getdata()
        nonblack = sum(1 for c in px if c != (0, 0, 0))
        pct = 100.0 * nonblack / max(1, im.width * im.height)
        im.save(p[:-4] + ".png")
        t = im.copy()
        t.thumbnail((320, 180))
        tiles.append((t, f"#{slot} {off} {im.width}x{im.height} {pct:.0f}%"))
        print(f"frame {frame} slot {slot:2} 0x{off} {im.width}x{im.height}: {pct:5.1f}% not black")
    cols = 4
    rows = (len(tiles) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * 330, rows * 205), (40, 40, 40))
    g = ImageDraw.Draw(sheet)
    for i, (t, label) in enumerate(tiles):
        x, y = (i % cols) * 330 + 5, (i // cols) * 205 + 5
        sheet.paste(t, (x, y))
        g.text((x, y + 182), label, fill=(255, 255, 0))
    out = os.path.join(d, f"sheet_f{frame:06d}.png")
    sheet.save(out)
    print("sheet:", out)
