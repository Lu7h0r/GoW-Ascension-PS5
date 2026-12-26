#!/usr/bin/env python3
"""The frames of a lab trace (trace-report.py's file) one by one: how long each took and how long the draw thread had nothing to do in it.

  trace-frames.py <trace.bin> ...
"""
import collections, struct, sys
for fn in sys.argv[1:]:
    d = open(fn, "rb").read(); ev = [struct.unpack_from("<QIIHHI", d, i) for i in range(0, len(d) // 24 * 24, 24)]
    fl = sorted(e[0] for e in ev if e[3] == 4)
    if len(fl) < 3: print(fn, "no frames"); continue
    dt = [(b - a) / 1000.0 for a, b in zip(fl, fl[1:])]
    def inside(sel):
        o = []
        for a, b in zip(fl, fl[1:]): o.append(sum(max(0, min(e[0] + e[1], b) - max(e[0], a)) for e in sel) / 1000.0)
        return o
    idle = inside([e for e in ev if e[3] in (3, 7)]); sl = inside([e for e in ev if e[3] == 5 and e[2] == 141]); w8 = inside([e for e in ev if e[3] == 2])
    h = collections.Counter(round(x) for x in dt); s = sorted(dt)
    print("%s: %d frames, mean %.2f ms, median %.2f, shortest %.2f, longest %.2f; draw thread idle %.2f ms, main thread asleep %.2f, waiting for jobs %.2f" %
          (fn.split("/")[-1], len(dt), sum(dt) / len(dt), s[len(s) // 2], s[0], s[-1], sum(idle) / len(dt), sum(sl) / len(dt), sum(w8) / len(dt)))
    print("   ms: " + "  ".join("%d x%d" % k for k in sorted(h.items())))
    print("   frame/idle/asleep: " + " ".join("%.1f/%.1f/%.1f" % x for x in list(zip(dt, idle, sl))[:22]))
