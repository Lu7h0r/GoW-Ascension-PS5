"""tour-compare.py <tour folder> [<tour folder> ...]: the same scenes of several chapter-tour.sh runs side by side, from the title's own log, from the
scene's start on: its [fps] lines (whole 5 s windows, one after the other: nothing is left out between them) and its [perf] lines (a short sample at the end of
each). Left out: windows over 60.5 fps (a loading screen runs uncapped) and the one with chapter-tour.sh's screenshot (it stops the picture for 1.2 s).
Printed for each: the mean of the 5 s windows, their lowest, the lowest short sample, frames of 33 ms or more."""
import glob, os, re, sys
T = sys.argv[1:]; R = {}
for t in T:
    for f in glob.glob(os.path.join(t, "ch*.log")):
        L = open(f, encoding="utf-8", errors="replace").read(); i = L.rfind("starting shortcut")
        if i < 0: continue
        w = []; p = []; long = 0; shot = False
        for m in re.finditer(r"^\[pace2\] per 5s: .*?>=33\.3 ms (\d+).*? mean ([\d.]+) ms|^\[fps\] ([\d.]+)|^\[perf\] fps=([\d.]+)|^\[hitch\] #\d+ frame \d+: (\d+) ms", L[i:], re.M):
            if m[5]: shot |= int(m[5]) > 1000
            elif m[4]: p.append(float(m[4]))
            elif m[3]:
                if not shot: w.append(float(m[3]))
                shot = False
            elif float(m[2]) < 250: long += int(m[1])
        w = [x for x in w[1:] if x <= 60.5]; p = [x for x in p[1:] if x <= 61]
        if w and p: R.setdefault(os.path.basename(f)[2:-4], {})[t] = (sum(w) / len(w), min(w), min(p), long, len(w))
print("%-6s" % "scene" + "".join("%-34s" % ("/".join(t.replace("\\", "/").rstrip("/").split("/")[-2:])) for t in T) + "\n      " + "".join("%-34s" % "5 s mean, low; short low; long" for t in T))
for s in sorted(R, key=lambda s: (s[0] == "s", int(s.lstrip("s")) if s.lstrip("s").isdigit() else 0)):
    print("%-6s" % s + "".join("%-34s" % ("%.1f, %.1f; %.1f; %d (%d windows)" % r if (r := R[s].get(t)) else "-") for t in T))
