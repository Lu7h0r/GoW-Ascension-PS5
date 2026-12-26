#!/usr/bin/env python3
"""The odd frames of a log of the flash catcher (sw flash N; rsx_flash.inc), worst first, and their pictures on one sheet a frame
(before, the odd one, after, the difference), made from the console's /data/GOWA/shots.

  flash-top.py <gowa.log> <out dir> [how many, default 8] [--no-fetch] [--long: only those of 2 frames or more]
"""
import os, re, sys
from concurrent.futures import ThreadPoolExecutor
import subprocess
import numpy as np
from PIL import Image
a = [x for x in sys.argv[1:] if not x.startswith("--")]; n = int(a[2]) if len(a) > 2 else 8; os.makedirs(a[1], exist_ok=True)
rx = re.compile(r"^\[flash\] frame (\d+): (\d+) blocks of \d+ for (\d+) frames?, the most (\d+) at (\d+),(\d+) of \S+( \(written\))?(.*)")
R = [m.groups() for m in (rx.match(l) for l in open(a[0], errors="replace")) if m]
print("%d odd frames, %d written; blocks: %s" % (len(R), sum(1 for r in R if r[6]), ", ".join("%d-%d: %d" % (x, y - 1, sum(x <= int(r[1]) < y for r in R)) for x, y in ((6, 12), (12, 25), (25, 50), (50, 100), (100, 1297)))))
top = sorted((r for r in R if r[6] and ("--long" not in sys.argv or int(r[2]) > 1)), key=lambda r: -int(r[1]))[:n]
def get(q):
    p = os.path.join(a[1], os.path.basename(q))
    if not os.path.exists(p): subprocess.run(["curl", "-s", "--max-time", "10", "ftp://" + os.environ["GOWA_PS5_HOST"] + ":2120/data/GOWA/shots/" + q, "-o", p])
if "--no-fetch" not in sys.argv:
    with ThreadPoolExecutor(3) as ex: list(ex.map(get, ["flash_%06d_%d.ppm" % (int(r[0]), k) for r in top for k in range(3)]))
S = []
for r in top:
    f = int(r[0]); print("frame %d: %s blocks for %s frame(s), most %s at %s,%s%s" % (f, r[1], r[2], r[3], r[4], r[5], re.sub(r"textures |missing draws 0, |occl late 0", "", r[7])[:170]))
    try: P = [np.asarray(Image.open(os.path.join(a[1], "flash_%06d_%d.ppm" % (f, k)))).astype(int) for k in range(3)]
    except Exception as e: continue
    d = np.clip((np.minimum(abs(P[1] - P[0]), abs(P[1] - P[2])) - abs(P[2] - P[0])) * 3, 0, 255)
    S.append(np.concatenate([P[0], P[1], P[2], d], 1).astype("uint8"))
if S: Image.fromarray(np.concatenate(S, 0)).save(os.path.join(a[1], "sheet.png")); print("sheet:", os.path.join(a[1], "sheet.png"), len(S), "rows")
