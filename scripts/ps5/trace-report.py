#!/usr/bin/env python3
"""Lays out a frame timeline taken by the lab's "trace <ms>" (ps3kit runtime/diag/ps3_trace.c).

  trace-report.py [trace.bin]          reads the file, or takes a new one from the console (--ms N)
  --frames N                           also print N frames as text rows (one column = 0.25 ms)
"""
import argparse, collections, ftplib, importlib.util, io, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
WID = {0: "CollisL", 3: "wid3", 7: "GeneralJob", 8: "sound", 9: "RenJob9", 10: "RenJob10", 11: "RenJob11", 12: "RenJob12",
       13: "RenderJobs", 14: "MeshProc", 15: "EDGE15", 16: "EDGE16", 17: "EDGE17"}
SITE = {0: "spin0", 1: "spin1", 2: "counters", 3: "frame top", 4: "graph node", 5: "graph end", 8: "RSX ref"}

def overlap(a0, a1, b0, b1): return max(0, min(a1, b1) - max(a0, b0))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file", nargs="?"); ap.add_argument("--ms", type=int, default=1500); ap.add_argument("--frames", type=int, default=0)
    ap.add_argument("--save"); a = ap.parse_args()
    if a.file: d = open(a.file, "rb").read()
    else:
        s = importlib.util.spec_from_file_location("gr", os.path.join(HERE, "gowa-remote.py")); gr = importlib.util.module_from_spec(s); s.loader.exec_module(gr)
        print(gr.lab("trace %d" % a.ms).strip())
        b = io.BytesIO(); f = gr.ftp(); f.retrbinary("RETR /data/GOWA/trace.bin", b.write); d = b.getvalue()
        if a.save: open(a.save, "wb").write(d)
    ev = [struct.unpack_from("<QIIHHI", d, i) for i in range(0, len(d) // 24 * 24, 24)]
    ev = [(t, t + n, x, k, i) for t, n, x, k, i, _ in ev]
    flips = sorted(e[0] for e in ev if e[3] == 4)
    if len(flips) < 3: print("no frames in it:", len(ev), "spans"); return
    t0, t1 = flips[0], flips[-1]; nf = len(flips) - 1
    ms = lambda us: us / 1000.0 / nf
    ev = [e for e in ev if e[1] > t0 and e[0] < t1]
    runs = sorted(e for e in ev if e[3] == 1)
    print("%d frames, %.2f ms each (%.1f fps); %d spans" % (nf, (t1 - t0) / 1000.0 / nf, nf * 1e6 / (t1 - t0), len(ev)))
    print("\nPPU main thread, ms a frame:")
    acc = collections.Counter(); cnt = collections.Counter()
    for e in ev:
        if e[3] == 2: k = "wait: " + SITE.get(e[4], "spin%d" % e[4])
        elif e[3] == 5: k = "lv2 %d" % e[2]
        elif e[3] == 6: k = "hle %08X" % e[2]
        else: continue
        acc[k] += e[1] - e[0]; cnt[k] += 1
    for k, v in acc.most_common(14): print("  %-22s %6.2f   x%.1f" % (k, ms(v), cnt[k] / nf))
    print("\nWalker, ms a frame:")
    acc = collections.Counter(); cnt = collections.Counter()
    for e in ev:
        if e[3] in (3, 7): k = "park" if e[3] == 3 else "wait %d" % e[4]; acc[k] += e[1] - e[0]; cnt[k] += 1
    for k, v in acc.most_common(8): print("  %-22s %6.2f   x%.1f" % (k, ms(v), cnt[k] / nf))
    print("\nSPU runs, ms a frame (all SPUs), runs, mean us, SPUs used:")
    w = collections.defaultdict(lambda: [0, 0, set()]); lane = collections.Counter()
    for e in runs:
        q = w[e[2] & 255]; q[0] += e[1] - e[0]; q[1] += 1; q[2].add(e[4]); lane[e[4]] += e[1] - e[0]
    for k, q in sorted(w.items(), key=lambda z: -z[1][0])[:18]:
        print("  %-11s %7.2f  x%-6.1f %7.1f us  on %s" % (WID.get(k, "wid%d" % k), ms(q[0]), q[1] / nf, q[0] / q[1], "".join(map(str, sorted(q[2])))))
    print("  busy per SPU: " + "  ".join("%d:%.0f%%" % (i, 100.0 * v / (t1 - t0)) for i, v in sorted(lane.items())))
    # what the SPUs did while the main thread waited, and which run ended last before each wait did
    for site in (4, 5, 2, 1, 0, 8, 3):
        W = [e for e in ev if e[3] == 2 and e[4] == site and e[1] - e[0] > 100]
        if not W: continue
        c = collections.Counter(); last = collections.Counter(); tot = 0
        for x in W:
            tot += x[1] - x[0]
            for r in runs:
                if r[0] > x[1]: break
                o = overlap(x[0], x[1], r[0], r[1])
                if o: c[r[2] & 255] += o
            z = [r for r in runs if x[0] - 2000 < r[1] <= x[1] + 60 and r[1] - r[0] > 25]
            if z: last[max(z, key=lambda r: r[1])[2] & 255] += 1
        print("\nWhile waiting at %s (%.2f ms a frame, %d waits over 0.1 ms): SPUs busy with %s; %.1f of 6 busy; last run before its end: %s" % (
            SITE.get(site, site), ms(tot), len(W), ", ".join("%s %.1f" % (WID.get(k, "wid%d" % k), v / tot) for k, v in c.most_common(7)),
            sum(c.values()) / tot, ", ".join("%s x%d" % (WID.get(k, "wid%d" % k), v) for k, v in last.most_common(5))))
    G = {0: "C", 3: "3", 7: "G", 8: "a", 9: "9", 10: "0", 11: "1", 12: "2", 13: "R", 14: "M", 15: "e", 16: "f", 17: "g"}
    for fr in range(min(a.frames, nf)):
        b0, b1 = flips[fr + 1 if nf > fr + 1 else fr], flips[fr + 2 if nf > fr + 1 else fr + 1]
        n = int((b1 - b0) / 250) + 1
        def row(sel, ch):
            r = [" "] * n; best = [0] * n
            for e in ev:
                if not sel(e): continue
                for c in range(max(0, int((e[0] - b0) // 250)), min(n, int((e[1] - b0) // 250) + 1)):
                    o = overlap(e[0], e[1], b0 + c * 250, b0 + c * 250 + 250)
                    if o > best[c]: best[c] = o; r[c] = ch(e)
            return "".join(r)
        print("\nframe %d: %.1f ms (one column 0.25 ms)" % (fr, (b1 - b0) / 1000.0))
        print("  main |%s|  digits: waits by site" % row(lambda e: e[3] == 2 and e[1] - e[0] > 60, lambda e: str(e[4])))
        print("  walk |%s|  P park, w idle" % row(lambda e: e[3] in (3, 7), lambda e: "P" if e[3] == 3 else "w"))
        for s in range(6): print("  spu%d |%s|" % (s, row(lambda e: e[3] == 1 and e[4] == s, lambda e: G.get(e[2] & 255, "?"))))
    if a.frames: print("  " + " ".join("%s=%s" % (v, WID[k]) for k, v in G.items()))
main()
