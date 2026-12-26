#!/usr/bin/env python3
"""A joblog.bin (joblog-report.py): how much of SPUs 0-3 is inside EDGE's jobs, and the time between one job and the next.

  joblog-gaps.py <joblog.bin> ...        (record kind 9 of edge_rgn.h; rdtsc cycles, ~1.6 GHz on the PS5)

The records do not say which SPU: a job is taken to follow the one that ended last before it began.
"""
import array, collections, sys
for fn in sys.argv[1:]:
    a = array.array("I"); a.frombytes(open(fn, "rb").read()); i = 0; n = len(a); js = []; base = None
    while i < n:
        k, l = a[i] >> 16, a[i] & 0xFFFF
        if l < 3 or i + l > n: break
        if k == 9:
            w = a[i + 3:i + l]
            if base is None: base = (w[7] - (1 << 30)) & 0xFFFFFFFF
            s = (w[7] - base) & 0xFFFFFFFF; js.append((s, s + w[1]))
        i += l
    js.sort(); print(fn)
    if len(js) < 9: print("  no jobs"); continue
    ends = []; gaps = []; busy = 0
    for s, e in js:
        busy += e - s; f = [x for x in ends if x <= s]
        if f: m = max(f); ends.remove(m); gaps.append(s - m)
        ends.append(e)
    span = max(e for s, e in js) - js[0][0]; sm = [g for g in gaps if g < 160000]; h = collections.Counter(min(g // 2000, 10) for g in sm)
    print("  %d jobs in %.1f ms: %.1f kcycles in a job; inside jobs %.0f%% of SPUs 0-3; most at once %d" % (len(js), span / 1.6e6, busy / len(js) / 1e3, 100 * busy / span / 4, len(ends)))
    print("  between two jobs: %.1f kcycles (%.0f%% of SPUs 0-3); %d longer than 100 us" % (sum(sm) / len(sm) / 1e3, 100 * sum(sm) / span / 4, len(gaps) - len(sm)))
    print("  by length (kcycles): " + "  ".join("%s: %.0f%%" % ("%d-%d" % (2 * x, 2 * x + 2) if x < 10 else "20+", 100 * v / len(sm)) for x, v in sorted(h.items())))
