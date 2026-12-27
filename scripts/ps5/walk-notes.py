#!/usr/bin/env python3
"""What the draw thread's texture checks and copy commands were (LD_WALK_SAMPLE=<file>'s 'N' records, rsx_live_draw.c).

    python3 scripts/ps5/walk-notes.py <walk.bin> [--last SECS] [--slow MS] [--draws MIN]

Bytes a frame by the reason a texture was read again, in slow frames and in the others; how many of them had really changed;
the largest textures; the copies (NV3089) by source, destination and size."""
import struct, sys, collections, bisect


def opt(name, d):
    return type(d)(sys.argv[sys.argv.index(name) + 1]) if name in sys.argv else d


d = open(sys.argv[1], "rb").read(); last, slow, mind = opt("--last", 45.0), opt("--slow", 17.2), opt("--draws", 0)
F, N, o = [], [], 0
while o + 8 <= len(d):
    k, n = struct.unpack_from("<II", d, o); o += 8
    if o + n > len(d): break
    if k == 0x46: F.append(struct.unpack_from("<31Q2I", d, o))
    elif k == 0x4E: N.append(struct.unpack_from("<Q8I", d, o))
    o += n
end = F[-1][0]; F = [f for f in F if f[0] > end - last * 1e6 and f[1] < 200000 and f[27] >= mind]; T = [f[0] for f in F]
own = lambda f: (f[1] - f[3] - f[5] - f[6]) / 1000
S = [own(f) > slow for f in F]; ns = sum(S), len(S) - sum(S); print("%d slow frames, %d others" % ns)


def why(a):   # LD_TEX_SWATCH's answer: asked 1, full 2, trust 4, clean 8, wrote 16
    loc, dyn, sw = a[4] & 1, a[6], a[7]
    w = "main" if loc else "local"
    if dyn != 0xFFFFFFFF and dyn <= 60: return w + ", changed " + ("< 8 frames ago" if dyn < 8 else "8-60 frames ago")
    if a[4] & 8: return w + ", young"
    if loc: return w + (", back after a gap" if a[4] & 4 else ", its turn")
    if sw & 8: return w + ", audit"
    if sw & 16: return w + ", written"
    if sw & 4: return w + ", first baseline"
    return w + (", marked just now" if sw & 1 else ", other")


R = [collections.defaultdict(lambda: [0, 0, 0]) for _ in range(2)]; big = collections.defaultdict(lambda: [0, 0, 0, collections.Counter()])
C = [collections.defaultdict(lambda: [0, 0]) for _ in range(2)]; ex = collections.Counter()
for n in N:
    i = bisect.bisect_left(T, n[0])
    if i >= len(F) or n[0] < T[i] - F[i][1]: continue
    s = 0 if S[i] else 1
    if n[1] == 0x54:
        r = R[s][why(n[0:1] + n[1:])] if 0 else R[s][why((0, 0, n[2], n[3], n[4], n[5], n[6], n[7], n[8]))]
        r[0] += n[3]; r[1] += 1; r[2] += n[4] >> 1 & 1
        b = big[(n[4] & 1, n[2], n[5] >> 16, n[5] & 0xFFFF, n[4] >> 8 & 0xFF)]; b[0] += n[3]; b[1] += 1; b[2] += n[4] >> 1 & 1
        b[3][why((0, 0, n[2], n[3], n[4], n[5], n[6], n[7], n[8]))] += 1
    elif n[1] == 0x42:
        w, h, bpp = n[4] >> 16, n[4] & 0xFFFF, n[7] & 0xFF
        k = ("local" if n[2] >> 28 == 0xC else "main") + " to " + ("local" if n[3] >> 28 == 0xC else "main") + ({0: ", pixels", 1: ", rows", 2: ", one block"}[n[7] >> 8 & 255])
        C[s][k][0] += w * h * bpp; C[s][k][1] += 1; ex[(k, w, h, bpp, n[5], n[6])] += w * h * bpp
for k in sorted(set(R[0]) | set(R[1]), key=lambda k: -R[0][k][0]):
    a, b = R[0][k], R[1][k]
    print("  %-34s slow %7.2f MB x%4.1f (%4.1f%% had changed)   others %7.2f MB x%4.1f (%4.1f%%)" % (
        k, a[0] / 1048576 / max(1, ns[0]), a[1] / max(1, ns[0]), 100 * a[2] / max(1, a[1]), b[0] / 1048576 / max(1, ns[1]), b[1] / max(1, ns[1]), 100 * b[2] / max(1, b[1])))
print("largest:")
for k, v in sorted(big.items(), key=lambda x: -x[1][0])[:14]:
    print("  %u:0x%08X %ux%u fmt 0x%02X: %.0f MB in %d checks, %d changed; %s" % (k[0], k[1], k[2], k[3], k[4], v[0] / 1048576, v[1], v[2], dict(v[3].most_common(3))))
print("copies:")
for k in sorted(set(C[0]) | set(C[1])): print("  %-28s slow %6.2f MB x%5.1f   others %6.2f MB x%5.1f" % (
    k, C[0][k][0] / 1048576 / max(1, ns[0]), C[0][k][1] / max(1, ns[0]), C[1][k][0] / 1048576 / max(1, ns[1]), C[1][k][1] / max(1, ns[1])))
for k, v in ex.most_common(8): print("   ", k, "%.1f MB" % (v / 1048576))
