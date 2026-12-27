#!/usr/bin/env python3
"""flight-report.py <log> [log ...]: chapter 22's flight (flight.sh) in each log: whole 5 s windows from the first view on (fps, draw thread ms a frame, us a
draw, draws a frame), then the flight's own sum: frames shown, and what the slowest two windows were. Runs of one name (a digit or letter at its end) also as a mean."""
import re, sys, os, collections, statistics as st
G = collections.defaultdict(list)
for p in sys.argv[1:]:
    t = open(p, encoding="latin-1").read(); i = t.rfind("starting shortcut"); t = t[i:]
    ev = [(m.start(), m.group(1), m.group(2)) for m in re.finditer(r"^\[fps\] ([\d.]+) \(frames \d+\.\.\d+ over ([\d.]+)s\)", t, re.M)]
    oc = [(m.start(), float(m.group(1)), float(m.group(2)), int(m.group(3))) for m in re.finditer(r"= ([\d.]+)us/draw, ([\d.]+)ms walker/frame, (\d+) draws/frame", t)]
    W = [(float(a), next(((u, w, d) for q, u, w, d in oc if q > s), (0, 0, 0))) for s, a, _ in ev]
    b = next((k for k, x in enumerate(W) if x[0] > 62), 0); W = W[b + 1:b + 6]
    lo = sorted(x[0] for x in W)[:2]; hi = [x[1] for x in W if x[1][2] >= 3000]
    n = os.path.basename(p)[:-4]; r = (sum(x[0] for x in W) * 5, lo[0], st.mean(x[1] for x in hi) if hi else 0, st.mean(x[0] for x in hi) if hi else 0)
    print("%-10s %s | %d frames, lowest %.1f; heavy windows %.2f ms, %.2f us a draw" % ((n, "  ".join("%.1f(%d: %.1f ms)" % (x[0], x[1][2], x[1][1]) for x in W)) + r))
    G[n.rstrip("0123456789").rstrip("_") if "-" not in n else n.split("-")[0]].append(r)
H = {}   # LD_PERF_HALF=1: the half seconds, laid over each other from the first with over 1,500 draws a frame
for p in sys.argv[1:]:
    t = open(p, encoding="latin-1").read(); t = t[t.rfind("starting shortcut"):]
    h = [tuple(float(x) for x in m) for m in re.findall(r"^\[half\] f \d+ fps ([\d.]+) ms ([\d.]+) gpu ([-\d.]+) spu ([\d.]+) rsx ([\d.]+) draws ([\d.]+) vtx ([\d.]+)", t, re.M)]
    b = next((k for k, x in enumerate(h) if x[5] > 1500), None)
    if b is not None: H[os.path.basename(p)[:-4]] = h[b:b + 44]
if H:
    print("half s | " + " | ".join("%-27s" % ("%s: ms spu gpu draws" % n)[:27] for n in H))
    for k in range(44): print("%5.1f  | " % (k / 2) + " | ".join("%6.2f %3.0f%% %3.0f%% %5.0f  %4s" % (x[1], x[3], x[2], x[5], "") if x else " " * 27 for x in (h[k] if k < len(h) else None for h in H.values())))
    for n, h in H.items(): w = sorted(h, key=lambda x: -x[1])[:9]; print("%-10s frames %d; the slowest 4.5 s: %.2f ms, %.0f draws, SPU %.0f%%" % (n, sum(x[0] for x in h) / 2, st.mean(x[1] for x in w), st.mean(x[5] for x in w), st.mean(x[3] for x in w)))
for k, v in G.items():
    if len(v) > 1: print("mean of %d %-8s %d frames, lowest %.1f; heavy windows %.2f ms, %.2f us a draw" % ((len(v), k) + tuple(st.mean(x[i] for x in v) for i in range(4))))
