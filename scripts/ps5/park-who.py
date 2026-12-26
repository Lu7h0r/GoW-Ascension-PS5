#!/usr/bin/env python3
"""Where the PPU main thread is while the walker (draw thread) stands on a park, from timelines of v01.01 on.

    py -3 scripts/ps5/park-who.py <functions.txt: one guest address in hex a line> <tr0.bin> [tr1.bin ...]

Kinds 9 and 10 of the timeline (cellGcmSys.c, gcm_tr_main_where): the main thread's return addresses as the park began,
every 100 us of it, and as it ended. Printed: the innermost title functions and whole call chains by share of the samples,
and how the wait's length splits by the function at each depth. The samples are taken from another thread: hints.
"""
import bisect, collections, statistics as st, sys
sys.path.insert(0, __file__.replace("\\", "/").rsplit("/", 1)[0])
import tags
F = sorted(int(x, 16) for x in open(sys.argv[1]).read().split())
def fn(a):
    i = bisect.bisect_right(F, a) - 1
    return "%08X" % F[i] if i >= 0 and a - F[i] < 0x20000 else "?%08X" % a
S = {0: [], 1: [], 2: []}; words = collections.Counter(); dur = []
for path in sys.argv[2:]:
    ev = sorted(tags.load(open(path, "rb").read()), key=lambda e: (e[0], e[4] & 255)); cur = {}
    dur += [e[1] - e[0] for e in ev if e[3] == 3 and e[1] - e[0] > 300]
    for e in ev:
        if e[3] == 10: words[("SPU PUT seen" if e[4] else "no SPU PUT", "jump" if e[2] >> 29 == 1 else "other %08X" % e[2])] += 1
        if e[3] != 9: continue
        k = (e[0], e[4] >> 8)
        if k not in cur: cur[k] = []; S[k[1]].append(cur[k])
        cur[k].append(e[2])
print("%d long parks, median %.2f ms; ended by %s" % (len(dur), st.median(dur) / 1000 if dur else 0, dict(words)))
for ph, name in ((0, "as a park begins"), (1, "while the walker watches one"), (2, "as a long one ends")):
    L = S[ph]; n = len(L) or 1; print("\n== %s: %d samples" % (name, len(L)))
    for what, key in (("return address", lambda c: "%08X in %s" % (c[0], fn(c[0]))), ("chain", lambda c: " < ".join(fn(a) for a in c[:7]))):
        for v, m in collections.Counter(key(c) for c in L).most_common(12): print("  %5.1f%% %s %s" % (100 * m / n, what, v))
