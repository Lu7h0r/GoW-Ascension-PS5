#!/usr/bin/env python3
"""The SPU load of the PC build in the opening cinematic (a scene with no player input, the same every run): runs
scripts/pc-run.ps1 to it, then sums the 5 s windows between --from and --to seconds: SPU worker time a frame (the
pool's "SPU slots: running" over the frames), the share of it queued for a worker, fps and draws a frame. Lower SPU ms
a frame = less SPU work. The pool runs 6 workers (this PC's rule), so the work is not capped by too few workers.

    py -3 scripts/spu-bench.py --name base
    py -3 scripts/spu-bench.py --name dof --env PS3_PATCHES="Disable SPU MLAA - God of War: Ascension (01)|Disable Depth of Field"
    py -3 scripts/spu-bench.py --name base --parse-only          # the log of an earlier run again
"""
import argparse
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LOGS = r"E:\gowa-win\src\ascension\build\logs"


def windows(path):
    t = 0.0
    rows, cur = [], {}
    for line in open(path, encoding="utf-8", errors="replace"):
        m = re.search(r"PAD_SCRIPT t=([0-9.]+)s", line)
        if m:
            t = float(m.group(1))
        m = re.match(r"^\[fps\] ([0-9.]+) \(frames (\d+)\.\.(\d+) over ([0-9.]+)s\)", line)
        if m:
            cur.update(fps=float(m.group(1)), frames=int(m.group(3)) - int(m.group(2)), t=t)
        m = re.search(r"^\[spurs\] per 5s: .*SPU slots: running (\d+) ms, filled-not-started (\d+) ms", line)
        if m:
            cur.update(spu=int(m.group(1)), queued=int(m.group(2)))
        m = re.match(r"^\[draws\] per 5s: (\d+) draws", line)
        if m:
            cur.update(draws=int(m.group(1)))
        if {"fps", "spu", "draws"} <= cur.keys():
            # after the last pad press the script time stands still: a window is 5 s
            cur["t"] = max(cur.get("t", 0.0), len(rows) * 5.0)
            rows.append(cur)
            cur = {}
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", required=True)
    ap.add_argument("--env", action="append", default=[], help="NAME=value for the game (repeatable)")
    ap.add_argument("--exe", default="")
    ap.add_argument("--seconds", type=int, default=80)
    ap.add_argument("--from", dest="t0", type=float, default=45)
    ap.add_argument("--to", dest="t1", type=float, default=70)
    ap.add_argument("--press-from", type=float, default=10)
    ap.add_argument("--press-to", type=float, default=None, help="last X press (default: --seconds - 5)")
    ap.add_argument("--parse-only", action="store_true")
    a = ap.parse_args()
    log = os.path.join(LOGS, a.name + ".log")
    if not a.parse_only:
        env = "@{" + "; ".join('%s = "%s"' % tuple(kv.split("=", 1)) for kv in a.env) + "}"
        press_to = a.press_to if a.press_to is not None else a.seconds - 5
        cmd = ('& "%s" -Seconds %d -SnapEvery 15 -Name %s -PressX 2 -PressFrom %g -PressTo %g -Env %s%s'
               % (os.path.join(HERE, "pc-run.ps1"), a.seconds, a.name, a.press_from, press_to, env,
                  (' -Exe "%s"' % a.exe) if a.exe else ""))
        subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", cmd],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    rows = [r for r in windows(log) if a.t0 <= r["t"] <= a.t1 and r["frames"] > 0]
    if not rows:
        sys.exit("no windows between %g and %g s in %s" % (a.t0, a.t1, log))
    fr = sum(r["frames"] for r in rows)
    spu = sum(r["spu"] for r in rows) / fr
    q = sum(r["queued"] for r in rows) / fr
    fps = sum(r["fps"] for r in rows) / len(rows)
    dpf = sum(r["draws"] for r in rows) / fr
    print("%-14s %2d windows  SPU %6.1f ms/frame  queued %5.1f  fps %5.1f  draws %5.0f/frame"
          % (a.name, len(rows), spu, q, fps, dpf))


if __name__ == "__main__":
    main()
