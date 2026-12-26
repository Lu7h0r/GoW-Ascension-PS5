#!/usr/bin/env python3
"""Reads the lab's "joblog <ms>" (joblog.bin, ps3_trace.h): every EDGE job, ZPASS report method, draw and flip of some frames.

  joblog-report.py <joblog.bin>     what a frame's EDGE time goes to, by the kind of job and by whether the object was seen
"""
import collections, struct, sys
TSC = 3.5e3   # cycles a us, about: only for the table's scale (the console's TSC is measured below when it can be)
d = open(sys.argv[1], "rb").read(); w = struct.unpack("<%dI" % (len(d) // 4), d)
jobs, walk, flips, i = [], [], [], 0
while i < len(w):
    k, n = w[i] >> 16, w[i] & 0xFFFF
    if n < 3: break
    t = w[i + 1] | w[i + 2] << 32; r = w[i + 3:i + n]
    if k == 1: jobs.append((t, r))
    elif k in (2, 3): walk.append((t, k, r))
    elif k == 4: flips.append(t)
    i += n
class J: pass
J_ = []
for t, r in jobs:
    j = J(); j.t = t; j.spu = r[0]; j.cyc = r[1]; j.ix = r[2]; j.cnt = r[3]; D = {14 + k: r[4 + k] for k in range(26)}; j.d = D
    L = r[30:74]; j.sl = [(L[2 * k] & 0x7FFF, L[2 * k + 1]) for k in range(22)]; j.mx = r[74:90]; j.my = r[90:106]; j.vb = r[106:146]
    j.kind = "pos" if D[19] == 0x32005A08 else "lit"; j.skin = D[18] >> 16; j.scr = (D[32] >> 16, D[32] & 0xFFFF); j.rec = D[22]; J_.append(j)
fr = collections.Counter(j.d[20] for j in J_)
print("%d jobs, %d walker records, %d flips; frame words:" % (len(J_), len(walk), len(flips)), dict(sorted(fr.items())))
# the walker: segments
seg = {}; rep = []; cur = []; live = 0; draws = {}
for t, k, r in walk:
    if k == 3:
        draws.setdefault(r[0] & 0x7FFFFFFF, []).append((t, r)); cur.append((t, r))
    elif r[0] == 0x17C8 and r[1] == 1: cur = []; live = 1
    elif r[0] == 0x1800 and r[1] >> 24 == 1:
        if live: rep.append((t, r[1] & 0xFFFFFF, list(cur)))
        live = 0; cur = []
if __name__ == "__main__":
    full = sorted(fr)[1:-1] if len(fr) > 2 else sorted(fr)
    nf = max(1, len(full)); S = [j for j in J_ if j.d[20] in full]
    tot = sum(j.cyc for j in S)
    def cls(j):
        if j.kind == "lit": return "lit, " + ("no record" if not j.rec else "hidden" if j.cnt == 0 else "seen")
        return "pos %dx%d" % j.scr
    c = collections.defaultdict(lambda: [0, 0, 0])
    for j in S: a = c[cls(j) + (" skinned" if j.skin else "")]; a[0] += 1; a[1] += j.cyc; a[2] += j.sl[11][0]
    print("whole frames: %d; %.0f jobs a frame, %.1f Mcycles a frame" % (nf, len(S) / nf, tot / nf / 1e6))
    for k, a in sorted(c.items(), key=lambda x: -x[1][1]): print("  %-28s %7.1f jobs  %5.1f%%  %6.1f kcycles each, %6.0f bytes of vertexes" % (k, a[0] / nf, 100 * a[1] / tot, a[1] / a[0] / 1e3, a[2] / a[0]))
    ixj = {}
    for j in S: ixj.setdefault(j.ix, []).append(j)
    print("reports: %d, with draws %d; draws of jobs' index addresses %d of %d" % (len(rep), sum(1 for r in rep if r[2]), sum(1 for a in draws if a in ixj), len(draws)))
