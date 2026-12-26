"""Record a PGO profile on the instrumented title: boot into a save copy, reset the counters at gameplay,
walk/fight by script (PAD_FILE) for --seconds, dump. usage: pgo_record.py <save root> <seconds> <tag>"""
import importlib.util, io, os, sys, time, ftplib, random
PROJ = os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")).replace("\\", "/")
spec = importlib.util.spec_from_file_location("gr", PROJ + "/scripts/ps5/gowa-remote.py"); gr = importlib.util.module_from_spec(spec); spec.loader.exec_module(gr)
root, secs, tag = sys.argv[1], int(sys.argv[2]), sys.argv[3]
if not root.startswith("/data/"): sys.exit(f"save root {root}: not a console path (Git Bash rewrites /data/...: export MSYS_NO_PATHCONV=1)")
PAD = "/data/GOWA/pad.txt"
log = open(f"{PROJ}/logs/ps5/pgo/rec-{tag}.txt", "a", encoding="utf-8")
def say(s):
    s = time.strftime("%H:%M:%S ") + s; print(s, flush=True); log.write(s + "\n"); log.flush()
def ftp_put(path, text):
    with gr.ftp() as f: f.storbinary("STOR " + path, io.BytesIO(text.encode()))
def ftp_size(path):
    try:
        with gr.ftp() as f:
            f.voidcmd("TYPE I"); return f.size(path)
    except Exception: return -1
gr.ensure_agent()
ftp_put(PAD, "")
original = gr.env_read()
presses = ",".join(f"{t}:0x4000" for t in range(20, 241, 2))
gr.env_write(gr.env_with(original, [f"PAD_SCRIPT={presses}", "PAD_SCRIPT_HOLD=6", "PS3_PAD_NO_HOST=1",
                                    f"PS3_SAVEDATA_ROOT={root}", f"PAD_FILE={PAD}", "PS3_TROPHY_DIR=/data/GOWA/bench-trophies"]))
try:
    say("restart: " + gr.agent(f"restart {gr.TITLE}"))
    t0 = time.time()
    while not gr.lab_up():
        if time.time() - t0 > 300: sys.exit("lab did not come up")
        time.sleep(3)
    say(f"lab up after {time.time() - t0:.0f} s")
finally:
    gr.env_write(original)
seen = 0; t1 = time.time()
while True:
    time.sleep(5)
    try: fps, spu, rsx, draws, raw = gr.stats_window()
    except OSError as e: say(f"lab: {e}"); continue
    say(f"waiting: fps={fps} draws/frame={draws}")
    seen = seen + 1 if (draws or 0) >= 300 else 0
    if seen >= 2: break
    if time.time() - t1 > 900: sys.exit("no gameplay in 900 s")
say("gameplay: " + gr.lab("pgo reset").strip().replace("\n", " | ")[:200])
# moves: (button mask, polls, left x, left y[, right x, right y]); 128 = centre; GoW's right stick = evade roll
MOVES = [(0, 60, 128, 10), (0x8000, 3, 128, 128), (0x8000, 3, 128, 128), (0x1000, 3, 128, 128), (0, 50, 20, 60),
         (0, 50, 236, 60), (0, 40, 128, 246), (0, 6, 128, 128, 250, 128), (0, 60, 128, 10), (0x8000, 3, 128, 10),
         (0, 50, 60, 10), (0x4000, 4, 128, 10), (0, 40, 200, 30), (0x1000, 3, 128, 128), (0, 60, 10, 128),
         (0, 6, 128, 128, 128, 5), (0, 60, 128, 10), (0, 50, 246, 128), (0x8000, 3, 128, 128), (0, 60, 128, 236)]
random.seed(tag)
t2 = time.time(); n = 0; last = t2
while time.time() - t2 < secs:
    if ftp_size(PAD) == 0:
        m = MOVES[n % len(MOVES)] if n % 3 else random.choice(MOVES)
        ftp_put(PAD, " ".join(f"0x{v:04X}" if i == 0 else str(v) for i, v in enumerate(m)) + "\n"); n += 1
    time.sleep(1)
    if time.time() - last >= 30:
        last = time.time()
        try: fps, spu, rsx, draws, raw = gr.stats_window(); say(f"t={time.time() - t2:4.0f}s moves {n} fps={fps} spu={spu} draws/frame={draws}")
        except OSError as e: say(f"lab: {e}")
ftp_put(PAD, "")
say("dump: " + gr.lab("pgo dump", 120).strip().replace("\n", " | ")[:300])
