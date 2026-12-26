#!/usr/bin/env python3
"""Reads a joblog.bin (joblog-report.py): where the time of each kind of EDGE job goes, between the marks of edge_rgn.h (record kind 9).

  joblog-stages.py <joblog.bin> [least share of a job shown, percent, default 1.5]
"""
import array, collections, sys
a = array.array("I"); a.frombytes(open(sys.argv[1], "rb").read()); lim = float(sys.argv[2]) if len(sys.argv) > 2 else 1.5
i = 0; acc = {}; n = len(a)
while i < n:
    k, l = a[i] >> 16, a[i] & 0xFFFF
    if l < 3 or i + l > n: break
    if k == 9:
        w = a[i + 3:i + l]; pos = w[2] == 0x32005A08; skin = (w[3] >> 16) and 0
        kind = "lit" if not pos and w[5] else "pos pre-pass" if (w[3] >> 24) == 2 else "shadow / other" if pos or (w[3] >> 24) == 1 else "lit, no record"
        if kind == "lit" and not w[4]: kind = "lit, hidden"
        d = acc.setdefault(kind, [0, 0, collections.OrderedDict()]); d[0] += 1; d[1] += w[1]
        for q in range(6, len(w) - 2, 2):
            dt = (w[q + 3] - w[q + 1]) & 0xFFFFFFFF
            if dt < w[1] + 100: e = d[2].setdefault((w[q], w[q + 2]), [0, 0]); e[0] += 1; e[1] += dt
    i += l
tot = sum(d[1] for d in acc.values()) or 1
for kind, (c, cyc, e) in sorted(acc.items(), key=lambda x: -x[1][1]):
    print("%-15s %6d jobs, %4.1f%% of the time, %.1f kcycles each" % (kind, c, 100 * cyc / tot, cyc / c / 1e3))
    for (p, q), (m, t) in sorted(e.items(), key=lambda x: -x[1][1]):
        if 100 * t / cyc >= lim and m > c / 20: print("    %05X -> %05X  %5.1f%%  %6.1f kcycles a job   (%.2f times a job, %.2f each)" % (p, q, 100 * t / cyc, t / c / 1e3, m / c, t / m / 1e3))
