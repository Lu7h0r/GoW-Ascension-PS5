"""heavy-ab.py <secs> "<A cmds>" "<B cmds>" [settle s]: paired A/B/B/A in one scene through the lab, for switches that change the
number of draws. Each side: the commands (";" between), a settle time, one "stats" window. Prints means and the paired differences of
frame time, draws a frame and the renderer's and the SPUs' share. Hold the placement first (lab: place f | place r)."""
import os
import importlib.util, sys, time, re, statistics as st
P = os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")).replace("\\", "/")
s = importlib.util.spec_from_file_location("gr", P + "/scripts/ps5/gowa-remote.py"); gr = importlib.util.module_from_spec(s); s.loader.exec_module(gr)
secs = float(sys.argv[1]); C = sys.argv[2:4]; settle = float(sys.argv[4]) if len(sys.argv) > 4 else .5
t0 = time.time(); R = []; k = 0
def one(i):
    for x in C[i].split(";"):
        if x.strip(): gr.lab(x.strip())
    time.sleep(settle)
    w = gr.stats_window(1.5) if gr.stats_window.__code__.co_argcount else gr.stats_window()
    return [float(v) for v in w[:4]]
while time.time() - t0 < secs:
    o = (0, 1) if k % 2 == 0 else (1, 0); k += 1
    r = {i: one(i) for i in o}
    if min(r[0][0], r[1][0]) < 5: continue
    R.append((r[0], r[1]))
    if "-v" in sys.argv: print(r[0], r[1], flush=True)
se = lambda v: st.stdev(v) / len(v) ** .5 if len(v) > 2 else 9
n = ["fps", "spu%", "rsx%", "draws"]
print("pairs", len(R), "| A", " ".join("%s %.1f" % (n[j], st.mean(a[j] for a, _ in R)) for j in range(4)),
      "| B", " ".join("%s %.1f" % (n[j], st.mean(b[j] for _, b in R)) for j in range(4)))
F = [1000 / b[0] - 1000 / a[0] for a, b in R]
print("B-A: frame %+.2f ms (error %.2f), draws %+.0f (error %.0f), rsx %+.1f points" %
      (st.mean(F), se(F), st.mean(b[3] - a[3] for a, b in R), se([b[3] - a[3] for a, b in R]), st.mean(b[2] - a[2] for a, b in R)))
