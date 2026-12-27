#!/usr/bin/env python3
"""flight-jobs.py <out prefix> [draws a frame, default 4000] [seconds after that, default 0] [seconds to wait, default 240]: started before a flight (flight.sh
with FLIGHT_JOBS, LD_PERF_HALF=1); waits for a half second with at least that many draws a frame, then takes a job log of 120 ms (joblog-report.py) and fetches it
as <out prefix>-jl.bin."""
import ftplib, io, re, subprocess, sys, time
IP = os.environ["GOWA_PS5_HOST"]; a = sys.argv[1:] + [None] * 4; out = a[0]; want = float(a[1] or 4000); late = float(a[2] or 0); end = time.time() + float(a[3] or 240)
L = "/data/GOWA/logs/gowa.log"
def con():
    f = ftplib.FTP(); f.connect(IP, 2120, 15); f.login(); f.voidcmd("TYPE I"); return f
def get(path, rest=None):
    f = con(); x = io.BytesIO(); f.retrbinary("RETR " + path, x.write, rest=rest); f.close(); return x.getvalue()
f = con(); at = f.size(L); f.close(); hit = None
while time.time() < end and not hit:
    try:
        f = con(); n = f.size(L); f.close()
        if n < at: at = 0   # the game was started again: a new log
        b = get(L, at) if n > at else b""; at += len(b)
    except Exception: time.sleep(1); continue
    hit = [m.group(0).decode() for m in re.finditer(rb"^\[half\].* draws (\d+).*$", b, re.M) if float(m.group(1)) >= want]
    if not hit: time.sleep(0.3)
if not hit: sys.exit("no half second with %d draws" % want)
time.sleep(late)
r = subprocess.run([sys.executable, "scripts/gowa-lab.py", IP, "joblog", "120"], capture_output=True, text=True, timeout=30); print(hit[-1], "|", (r.stdout.strip().split("\n") or [""])[-1][:120])
time.sleep(1); open(out + "-jl.bin", "wb").write(get("/data/GOWA/joblog.bin"))
