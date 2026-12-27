#!/usr/bin/env python3
"""Which work the draw thread's slow frames have that the others have not (LD_WALK_SAMPLE=<file>, rsx_live_draw.c).

    python3 scripts/ps5/walk-sample.py <walk.bin> <linked ELF> [--last SECS] [--slow MS] [--top N] [--callers] [--runs] [--draws MIN]

Frames whose own work (the gap without the wait for the flip and for the game) is over --slow ms (default 17.2) against the
rest: the mean of every sum the frame kept, then the samples by function, in ms a frame. --callers: by any function in the
chain (a scan of the stack: now and then a stale one). --runs: the stretches of slow frames, one line each. --draws: only frames with at least that many draws."""
import os, struct, subprocess, sys, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from importlib import import_module
HT = "pso_us pso_n psowait_us pso_skip tex_us tex_n hash_us create_us ring_us ring_n copy_us tex_bytes hold_us watch_us watch_n".split()
W = "walk game sema flip-pace report park spu-hold other".split()


def opt(name, d):
    return type(d)(sys.argv[sys.argv.index(name) + 1]) if name in sys.argv else d


def main():
    d = open(sys.argv[1], "rb").read(); elf = sys.argv[2]
    last, slow, top = opt("--last", 45.0), opt("--slow", 17.2), opt("--top", 40)
    S, F, eh, o = [], [], 0, 0
    while o + 8 <= len(d):
        k, n = struct.unpack_from("<II", d, o); o += 8
        if o + n > len(d): break
        if k == 0x53: S.append(struct.unpack_from("<18Q", d, o))
        elif k == 0x46: F.append(struct.unpack_from("<31Q2I", d, o))
        elif k == 0x48: eh = struct.unpack_from("<Q", d, o)[0]
        o += n
    end = F[-1][0]; F = [f for f in F if f[0] > end - last * 1e6 and f[1] < 200000 and f[27] >= opt("--draws", 0)]; S.sort()
    own = lambda f: (f[1] - f[2 + 1] - f[2 + 3] - f[2 + 4]) / 1000   # without: waiting for the game, the flip, the report
    A, B = [f for f in F if own(f) > slow], [f for f in F if own(f) <= slow]
    print("%d frames, %d slow (> %.1f ms of own work); own work %.2f against %.2f ms" % (
        len(F), len(A), slow, sum(map(own, A)) / max(1, len(A)), sum(map(own, B)) / max(1, len(B))))
    if not A or not B: return
    m = lambda L, i: sum(f[i] for f in L) / len(L)
    names = ["gap"] + W + HT + ["flush_wait", "present", "draws", "vtx", "files", "file_bytes"]
    for i, n in enumerate(names, 1):
        a, b = m(A, i), m(B, i)
        if a or b: print("  %-12s %12.1f %12.1f  %+.1f" % (n, a, b, a - b))
    if "--runs" in sys.argv:
        r = []
        for f in F:
            if own(f) > slow and r and f[0] - r[-1][-1][0] < 150000: r[-1].append(f)
            elif own(f) > slow: r.append([f])
        for g in r:
            if len(g) >= 3: print("  run at %6.2f s before the end: %3d frames, own %.1f ms, draws %d, tex %d (%.2f ms, %.2f MB)" % (
                (end - g[0][0]) / 1e6, len(g), sum(map(own, g)) / len(g), m(g, 27), m(g, 15), m(g, 14) / 1000, m(g, 21) / 1048576))
    if "--hash" in sys.argv:
        for L, n in ((A, "slow"), (B, "other")):
            h = sorted(f[16] for f in L); print("  hash us a frame, %s: median %d, 75%% %d, 90%% %d, 99%% %d, most %d" % (n, h[len(h) // 2], h[len(h) * 3 // 4], h[len(h) * 9 // 10], h[len(h) * 99 // 100], h[-1]))
        for t in (0, 500, 1000, 2000, 3000):
            g = [f for f in F if t <= f[16] < {0: 500, 500: 1000, 1000: 2000, 2000: 3000, 3000: 1e9}[t]]
            if g: print("  frames with hash %d+ us: %d, own %.2f ms, own without the hash %.2f, slow %d%%" % (t, len(g), sum(map(own, g)) / len(g), sum(own(f) - f[16] / 1000 for f in g) / len(g), 100 * sum(own(f) > slow for f in g) / len(g)))
        print("  slow frames that would not be without the hash: %d of %d" % (sum(own(f) - f[16] / 1000 <= slow for f in A), len(A)))
    bias = eh - import_module("symbolize-threads").section_addr(elf, ".eh_frame_hdr")
    import bisect
    T = [f[0] for f in F]; isslow = [own(f) > slow for f in F]; ca, cb = collections.Counter(), collections.Counter(); na = nb = 0
    addr = set()
    use = []
    for s in S:
        i = bisect.bisect_left(T, s[0])
        if i >= len(F) or s[0] < T[i] - F[i][1]: continue
        use.append((isslow[i], s[1:])); addr.update(a for a in s[1:] if a and a < eh)
    L = sorted(addr)
    o = subprocess.run(["llvm-symbolizer-22", "--obj", elf, "--functions=linkage", "--no-demangle", "--no-inlines"],
                       input="".join("%#x\n" % (a - bias) for a in L), capture_output=True, text=True).stdout
    name = {a: b.strip().split("\n")[0] for a, b in zip(L, [b for b in o.split("\n\n") if b.strip()])}
    calls = "--callers" in sys.argv
    for sl, pcs in use:
        c = ca if sl else cb
        if sl: na += 1
        else: nb += 1
        if calls:
            for n in {name.get(a, "[system]") for a in pcs if a}: c[n] += 1
        elif pcs[0] < eh: c[name.get(pcs[0], "?")] += 1
        else: c["[system] < " + next((name[a] for a in pcs[1:] if a in name), "?")] += 1
    wa, wb = m(A, 2) / 1000, m(B, 2) / 1000   # samples are taken while it walks: their share of the walking
    print("samples: slow %d, other %d; walking %.2f against %.2f ms a frame" % (na, nb, wa, wb))
    R = sorted(set(ca) | set(cb), key=lambda n: -(ca[n] / na * wa - cb[n] / nb * wb))
    for n in R[:top]: print("  %+6.2f ms  (%5.2f, %5.2f)  %s" % (ca[n] / na * wa - cb[n] / nb * wb, ca[n] / na * wa, cb[n] / nb * wb, n))


main()
