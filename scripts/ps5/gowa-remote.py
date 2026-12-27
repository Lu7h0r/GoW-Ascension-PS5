"""Remote control of God of War: Ascension's PS5 title (PPSA98200) from the PC: no hands on the console.

    py -3 scripts/ps5/gowa-remote.py status                  the running app (the agent) and the game's lab
    py -3 scripts/ps5/gowa-remote.py launch | kill | restart  start / close / close and start the title
    py -3 scripts/ps5/gowa-remote.py env                     /data/GOWA/env.txt as it is
    py -3 scripts/ps5/gowa-remote.py restore                 env.txt as it was before a bench that was stopped in the middle
    py -3 scripts/ps5/gowa-remote.py env NAME=VALUE ...      set these lines (others kept); NAME= removes one
    py -3 scripts/ps5/gowa-remote.py bench [--seconds 60] [--env NAME=VALUE ...] [--name tag] [--profile]
                                           [--lab "command" ...]
        restart the title with X pressed every 2 s (PAD_SCRIPT: through the menus into the last save), wait for
        gameplay (>= --min-draws draws a frame in two 5 s windows), then the lab's stats every 5 s for --seconds;
        prints each window and the average; logs/ps5/bench/<name>.txt. env.txt goes back to what it was as soon as
        the game has started (it reads env.txt once, at boot), so the next manual launch is a normal one. --lab:
        lab commands sent at the end (their answers printed and logged), "edge" for the native EDGE hooks' counts.
    py -3 scripts/ps5/gowa-remote.py lab "command"           one lab command (the game running), its answer
    py -3 scripts/ps5/gowa-remote.py measure [--seconds 30] [--name tag] [--lab "command" ...]
        no restart: the lab commands first (a live switch: "edge fast 0"), 5 s to settle, then the stats every 5 s
        for --seconds (an A/B inside one session); logs/ps5/bench/<name>.txt

The agent is PS5_Vulkan's ps5vkctl (GPL-3.0, payload/ps5vkctl/main.c, port 9111: ping, status, launch, kill,
restart <TITLEID>; it closes a title only when it really is the running one). It lives until the console
reboots; this script loads it through the ELF loader (port 9021) when it does not answer (ps5/remote-ps5vkctl.elf,
built by PS5_Vulkan's tools/build-ps5vkctl.sh). FTP: zftpd on 2120. The game's lab: port 9334 (scripts/gowa-lab.py).
"""
import argparse
import ftplib
import io
import os
import re
import socket
import sys
import time

# the PS5 (DHCP: it moved from .118 to .143 on 2026-12-09); GOWA_PS5_HOST=<ip> overrides
HOST = os.environ.get("GOWA_PS5_HOST", "ps5.local")
TITLE = "PPSA98200"
AGENT_PORT, ELF_PORT, LAB_PORT, FTP_PORT = 9111, 9021, 9334, 2120
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
AGENT_ELF = os.path.join(ROOT, "ps5", "remote-ps5vkctl.elf")
ENV_PATH = "/data/GOWA/env.txt"
ENV_KEPT = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "logs", "ps5", "env-normal.txt")


def agent(cmd, timeout=200):
    with socket.create_connection((HOST, AGENT_PORT), timeout=6) as s:
        s.sendall(cmd.encode() + b"\n")
        s.settimeout(timeout)
        data = b""
        while True:
            chunk = s.recv(4096)
            if not chunk:
                break
            data += chunk
    return data.decode(errors="replace").strip()


def ensure_agent():
    try:
        return agent("ping", 10)
    except OSError:
        pass
    with socket.create_connection((HOST, ELF_PORT), timeout=10) as s:
        s.sendall(open(AGENT_ELF, "rb").read())
        s.shutdown(socket.SHUT_WR)
    for _ in range(20):
        time.sleep(1)
        try:
            return agent("ping", 10)
        except OSError:
            pass
    sys.exit("the agent did not come up (is the ELF loader on 9021 running?)")


def lab(cmd, timeout=40):
    with socket.create_connection((HOST, LAB_PORT), timeout=6) as s:
        s.sendall(cmd.encode() + b"\n")
        s.settimeout(timeout)
        data = b""
        while not data.endswith(b"\n.\n"):
            chunk = s.recv(65536)
            if not chunk:
                break
            data += chunk
    return data.decode(errors="replace")


def lab_up():
    try:
        with socket.create_connection((HOST, LAB_PORT), timeout=3):
            return True
    except OSError:
        return False


def ftp():
    f = ftplib.FTP()
    f.connect(HOST, FTP_PORT, timeout=30)
    f.login()
    f.voidcmd("TYPE I")
    return f


def env_read():
    f = ftp()
    buf = io.BytesIO()
    try:
        f.retrbinary("RETR " + ENV_PATH, buf.write)
    except ftplib.error_perm:
        pass
    f.quit()
    return buf.getvalue().decode(errors="replace")


def env_write(text):
    f = ftp()
    f.storbinary("STOR " + ENV_PATH, io.BytesIO(text.encode()))
    f.quit()


def env_with(text, pairs):
    lines = text.splitlines()
    for pair in pairs:
        name, _, value = pair.partition("=")
        lines = [l for l in lines if not l.strip().startswith(name + "=")]
        if value:
            lines.append(f"{name}={value}")
    return "\n".join(lines).strip() + "\n"


def stats_window():
    """One lab 'stats' answer -> (fps, spu, rsx, draws a frame or None, raw)."""
    text = lab("stats")
    perf = re.findall(r"^\[perf\] fps=([0-9.]+) ms=[0-9.]+ cpu=\d+ gpu=\d+ spu=(\d+) rsx=(\d+)", text, re.M)
    draws = re.findall(r"^\[occl\] window:.*?, (\d+) draws/frame", text, re.M)
    if not perf:
        return None, None, None, None, text
    fps, spu, rsx = perf[-1]
    return float(fps), int(spu), int(rsx), int(draws[-1]) if draws else None, text


def bench(args):
    ensure_agent()
    original = env_read()
    if "PAD_SCRIPT=" in original:   # 2026-12-26: a test stopped in the middle left its lines there
        sys.exit("env.txt on the console still holds a test's lines (PAD_SCRIPT): restore it first (gowa-remote.py restore)")
    os.makedirs(os.path.dirname(ENV_KEPT), exist_ok=True)
    with open(ENV_KEPT, "w", encoding="utf-8", newline="") as f:   # for "restore", should this run be stopped in the middle
        f.write(original)
    presses = ",".join(f"{t}:0x4000" for t in range(args.press_from, args.press_to + 1, args.press_every))[:4000]
    extra = list(args.env or [])
    # PS3_PAD_NO_HOST=1: port 0 is a virtual pad, the real controller left out. With the DualSense asleep (the PS5 turns
    # it off when idle) the scripted X presses never got past the title menu (2026-12-09); extra --env can set it to 0.
    # a script's trophies go to a list of their own (2026-12-26: one was earned in the player's); --env PS3_TROPHY_DIR=... overrides
    env_write(env_with(original, [f"PAD_SCRIPT={presses}", "PAD_SCRIPT_HOLD=6", "PS3_PAD_NO_HOST=1", "PS3_TROPHY_DIR=/data/GOWA/bench-trophies"] + extra))
    try:
        print("restart:", agent(f"restart {TITLE}"))
        t0 = time.time()
        while not lab_up():
            if time.time() - t0 > 240:
                sys.exit("the game's lab did not come up in 240 s")
            time.sleep(3)
        print(f"lab up after {time.time() - t0:.0f} s")
    finally:
        env_write(original)   # the game has read it (or never will): the next manual launch is a normal one
    out = os.path.join(ROOT, "logs", "ps5", "bench")
    os.makedirs(out, exist_ok=True)
    log = open(os.path.join(out, (args.name or time.strftime("%Y%m%d-%H%M%S")) + ".txt"), "w", encoding="utf-8")
    log.write(f"env: {extra}\n")
    seen, start, rows = 0, None, []
    deadline = time.time() + 400
    while time.time() < deadline:
        time.sleep(5)
        try:
            fps, spu, rsx, draws, raw = stats_window()
        except OSError as e:
            print("lab:", e)
            continue
        line = f"t={time.time() - t0:5.0f}s fps={fps} spu={spu} rsx={rsx} draws/frame={draws}"
        print(line)
        log.write(line + "\n")
        if start is None:
            seen = seen + 1 if (draws or 0) >= args.min_draws else 0
            if seen >= 2:
                start = time.time()
                print(f"-- gameplay: measuring {args.seconds} s")
                if args.profile:
                    lab("profile on")
        elif fps is not None:
            rows.append((fps, spu, rsx, draws))
            if time.time() - start >= args.seconds:
                break
    if args.profile and start is not None:
        lab("profile off")
    if rows:
        n = len(rows)
        avg = [sum(r[i] for r in rows if r[i] is not None) / max(1, sum(1 for r in rows if r[i] is not None)) for i in range(4)]
        summary = (f"== {args.name or ''} {extra}: {n} windows, fps {avg[0]:.1f} (min {min(r[0] for r in rows):.1f}), "
                   f"spu {avg[1]:.0f}%, rsx {avg[2]:.0f}%, draws/frame {avg[3]:.0f}")
        print(summary)
        log.write(summary + "\n")
    else:
        print("== no gameplay windows measured")
    for cmd in args.lab or []:
        try:
            answer = lab(cmd).rstrip("\n.").rstrip()
        except OSError as e:
            answer = f"lab: {e}"
        print(f"-- lab {cmd}:\n{answer}")
        log.write(f"-- lab {cmd}:\n{answer}\n")
    log.close()


def measure(args):
    """the running game: --lab commands, then the stats for --seconds (an A/B of a live switch in one session)"""
    out = os.path.join(ROOT, "logs", "ps5", "bench")
    os.makedirs(out, exist_ok=True)
    log = open(os.path.join(out, (args.name or time.strftime("%Y%m%d-%H%M%S")) + ".txt"), "w", encoding="utf-8")
    for cmd in args.lab or []:
        answer = lab(cmd).rstrip("\n.").rstrip()
        print(f"-- lab {cmd}: {answer[:200]}")
        log.write(f"-- lab {cmd}: {answer}\n")
    time.sleep(5)
    lab("stats")   # the window that held the switch
    rows, t0 = [], time.time()
    while time.time() - t0 < args.seconds:
        time.sleep(5)
        fps, spu, rsx, draws, _ = stats_window()
        line = f"t={time.time() - t0:5.0f}s fps={fps} spu={spu} rsx={rsx} draws/frame={draws}"
        print(line)
        log.write(line + "\n")
        if fps is not None:
            rows.append((fps, spu, rsx, draws))
    if rows:
        n = len(rows)
        avg = [sum(r[i] for r in rows if r[i] is not None) / max(1, sum(1 for r in rows if r[i] is not None)) for i in range(4)]
        summary = (f"== {args.name or ''} {args.lab or []}: {n} windows, fps {avg[0]:.1f} (min {min(r[0] for r in rows):.1f}), "
                   f"spu {avg[1]:.0f}%, rsx {avg[2]:.0f}%, draws/frame {avg[3]:.0f}")
        print(summary)
        log.write(summary + "\n")
    log.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd")
    ap.add_argument("rest", nargs="*")
    ap.add_argument("--seconds", type=int, default=60)
    ap.add_argument("--env", action="append")
    ap.add_argument("--name")
    ap.add_argument("--profile", action="store_true")
    ap.add_argument("--lab", action="append")
    ap.add_argument("--min-draws", type=int, default=150)
    ap.add_argument("--press-from", type=int, default=20)
    ap.add_argument("--press-to", type=int, default=140)
    ap.add_argument("--press-every", type=int, default=2)
    args = ap.parse_args()
    if args.cmd == "status":
        print("agent:", ensure_agent())
        print("app:", agent("status"))
        print("lab:", "up" if lab_up() else "down")
        if "PAD_SCRIPT=" in env_read():
            print("env.txt: STILL HOLDS A TEST'S LINES (a test is starting right now, or one was stopped in the middle: restore)")
    elif args.cmd == "restore":
        kept = open(ENV_KEPT, encoding="utf-8", newline="").read()
        if "PAD_SCRIPT=" in kept:
            sys.exit("the kept copy is a test's as well: " + ENV_KEPT)
        env_write(kept)
        print(env_read())
    elif args.cmd in ("launch", "kill", "restart"):
        ensure_agent()
        print(agent(f"{args.cmd} {TITLE}"))
    elif args.cmd == "env":
        if args.rest:
            env_write(env_with(env_read(), args.rest))
        print(env_read())
    elif args.cmd == "bench":
        bench(args)
    elif args.cmd == "measure":
        measure(args)
    elif args.cmd == "lab":
        print(lab(" ".join(args.rest)).rstrip("\n.").rstrip())
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
