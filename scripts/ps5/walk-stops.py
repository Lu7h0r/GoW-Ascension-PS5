"""What the draw thread does in its stops: the samples of a walk.bin (walk-sample.py) that fall into frames of --from to --to ms.

    python3 scripts/ps5/walk-stops.py <walk.bin> <linked ELF of that very build> [--from MS] [--to MS] [--depth N] [--top N]

Run in WSL (llvm-symbolizer-22). First the frames, then the time by the innermost function of ours (what the thread waits in or the system does for it is
counted there), by every function on the stack, and the call chains. The stack is scanned, not unwound: a stale name now and then."""
import bisect, collections, os, struct, subprocess, sys
from importlib import import_module
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); section_addr = import_module("symbolize-threads").section_addr
opt = lambda n, v: float(sys.argv[sys.argv.index(n) + 1]) if n in sys.argv else v
d = open(sys.argv[1], "rb").read(); elf = sys.argv[2]; S = []; R = []; N = []; F = []; o = 0; eh = 0
while o + 8 <= len(d):
    k, n = struct.unpack_from("<II", d, o); o += 8
    if o + n > len(d): break
    if k == 0x53: S.append(struct.unpack_from("<18Q", d, o))
    elif k == 0x52: R.append(struct.unpack_from("<18Q", d, o))
    elif k == 0x4E: N.append(struct.unpack_from("<Q8I", d, o))
    elif k == 0x46: F.append(struct.unpack_from("<31Q2I", d, o))
    elif k == 0x48: eh = struct.unpack_from("<Q", d, o)[0]
    o += n
R.sort(); tr = [s[0] for s in R]; S.sort(); ts = [s[0] for s in S]; lo, hi = opt("--from", 40) * 1000, opt("--to", 400) * 1000; depth, top = int(opt("--depth", 5)), int(opt("--top", 30))
fr = [f for f in F if lo <= f[1] <= hi]; bias = eh - section_addr(elf, ".eh_frame_hdr"); pick = []; pickr = []
for f in fr:
    a = [s for s in S[bisect.bisect_left(ts, f[0] - f[1]):bisect.bisect_left(ts, f[0])]]
    print("frame at %7.2f s: %4.0f ms, %3d samples, %d draws, %d files, %.1f MB read" % ((f[0] - F[0][0]) / 1e6, f[1] / 1000, len(a), f[27], f[29], f[30] / 1048576))
    pick += [(s, f[1] / 1000 / max(1, len(a))) for s in a]
    b = R[bisect.bisect_left(tr, f[0] - f[1]):bisect.bisect_left(tr, f[0])]; pickr += [(s, f[1] / 1000 / max(1, len(b))) for s in b]
    for kind, name in ((0x4D, "made"), (0x6D, "given back")):        # ps5_gpumem.c: v = KB, us, 1 = the 4 GB window | 2 = from what was kept, thread
        for thr in sorted({n[5] for n in N if n[1] == kind}):
            q = [n for n in N if n[1] == kind and n[5] == thr and f[0] - f[1] <= n[0] < f[0]]
            if q: print("      graphics memory %s by thread %x: %d calls, %.1f ms (longest %.1f), %.1f MB, %d from what was kept; KB: %s" % (name, thr, len(q), sum(n[3] for n in q) / 1000, max(n[3] for n in q) / 1000,
                        sum(n[2] for n in q) / 1024, sum(n[4] >> 1 & 1 for n in q), ", ".join("%dx%d" % (c, z) for z, c in collections.Counter(n[2] for n in q).most_common(6))))
ad = sorted({x for s, _ in pick + pickr for x in s[1:] if 0 < x < eh}); ask = "".join("%#x\n" % (x - bias) for x in ad)
r = subprocess.run(["llvm-symbolizer-22", "--obj", elf, "--functions=linkage", "--no-demangle", "--no-inlines"], input=ask, capture_output=True, text=True).stdout
nm = {a: b.strip().split("\n")[0] for a, b in zip(ad, [b for b in r.split("\n\n") if b.strip()])}
def show(what, pick):
    inn, incl, chain, tot = collections.Counter(), collections.Counter(), collections.Counter(), 0
    for s, w in pick:
        names = []; tot += w
        for x in s[1:]:
            q = nm.get(x)
            if q and q != "??" and (not names or names[-1] != q): names.append(q)
        first = names[0] if names else "?"; inn[("" if s[1] in nm else "[system] < ") + first] += w
        for q in set(names): incl[q] += w
        chain[" < ".join(q[:40] for q in names[:depth])] += w
    print("\n%s: %.0f ms in %d frames; by the innermost function of ours" % (what, tot, len(fr)))
    for C, t in ((inn, top), (incl, top), (chain, top)):
        for q, v in C.most_common(t): print("  %6.1f ms %4.1f%%  %s" % (v, 100 * v / max(tot, 1), q))
        print()
show("the draw thread", pick)
if pickr: show("the recorder", pickr)
