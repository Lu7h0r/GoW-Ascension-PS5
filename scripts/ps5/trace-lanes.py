#!/usr/bin/env python3
"""A trace.bin (trace-report.py): which work each SPU did, ms a frame, and what ran on SPUs 0-3 beside EDGE.

  trace-lanes.py <trace.bin> ...
"""
import collections, struct, sys
WID = {0: "CollisL", 7: "GeneralJob", 8: "sound", 9: "RenJob9", 10: "RenJob10", 11: "RenJob11", 12: "RenJob12", 13: "RenderJobs", 14: "MeshProc", 15: "EDGE15", 16: "EDGE16", 17: "EDGE17"}
for fn in sys.argv[1:]:
    d = open(fn, "rb").read(); ev = [struct.unpack_from("<QIIHHI", d, i) for i in range(0, len(d) // 24 * 24, 24)]
    flips = sorted(t for t, n, x, k, i, _ in ev if k == 4)
    if len(flips) < 3: print(fn, "no frames"); continue
    t0, t1 = flips[0], flips[-1]; nf = len(flips) - 1; ms = lambda v: v / 1000.0 / nf
    lane = collections.defaultdict(collections.Counter); tot = collections.Counter()
    for t, n, x, k, i, _ in ev:
        if k == 1 and t + n > t0 and t < t1: lane[WID.get(x & 255, "wid%d" % (x & 255))][i] += n
    print("%s: %d frames, %.2f ms each\n  %-11s%s    0-3   4-5" % (fn, nf, ms(t1 - t0), "", "".join("  SPU%d" % i for i in range(6))))
    for k, c in sorted(lane.items(), key=lambda z: -sum(z[1].values())):
        for i in range(6): tot[i] += c[i]; tot["e" if k.startswith("EDGE") else "o"] += c[i] if i < 4 else 0
        if ms(sum(c.values())) >= 0.3: print("  %-11s" % k + "".join("%6.2f" % ms(c[i]) for i in range(6)) + " %6.2f%6.2f" % (ms(sum(c[i] for i in range(4))), ms(c[4] + c[5])))
    print("  %-11s" % "all" + "".join("%6.2f" % ms(tot[i]) for i in range(6)) + "   SPUs 0-3: EDGE %.2f, other work %.2f; free on 4 and 5: %.2f" % (ms(tot["e"]), ms(tot["o"]), 2 * ms(t1 - t0) - ms(tot[4] + tot[5])))
