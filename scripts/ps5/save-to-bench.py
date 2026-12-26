#!/usr/bin/env python3
"""Copies the player's God of War: Ascension saves on the PS5 to a bench save folder, so a bench or profile run can
boot exactly where the player saved without ever touching the real saves (the game is booted with
PS3_SAVEDATA_ROOT=<bench folder>; cellSaveData.c save_root_get).

    py -3 scripts/ps5/save-to-bench.py <bench folder name, e.g. benchsave3> [console ip, else GOWA_PS5_HOST] [port=2120]

1. downloads BCUS98232-PROFDATA-0 and BCUS98232-SYSDATA from the real save folder (read only) to
   work/save-<bench>-<time>/ on the PC (also a backup of the player's saves),
2. uploads that copy to /data/GOWA/<bench>/ and reads every file back to check it,
3. prints the newest slot (DATFEST byte 0x10 = the last slot used, which "Continue" loads).
The real save folder is only read.
"""
import ftplib, io, os, sys, time

REAL = "/data/GOWA/gamedata/dev_hdd0/home/00000001/savedata"
DIRS = ("BCUS98232-PROFDATA-0", "BCUS98232-SYSDATA")
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def main():
    if len(sys.argv) < 2 or "/" in sys.argv[1] or sys.argv[1] in ("", "gamedata"):
        sys.exit(__doc__)
    bench = sys.argv[1]
    host = sys.argv[2] if len(sys.argv) > 2 else __import__("os").environ["GOWA_PS5_HOST"]
    port = int(sys.argv[3]) if len(sys.argv) > 3 else 2120
    local = os.path.join(ROOT, "work", f"save-{bench}-{time.strftime('%Y%m%d-%H%M%S')}")
    ftp = ftplib.FTP()
    ftp.connect(host, port, timeout=60)
    ftp.login()
    copied = {}
    for d in DIRS:
        os.makedirs(os.path.join(local, d), exist_ok=True)
        names = [n for n in ftp.nlst(f"{REAL}/{d}") if n not in (".", "..")]
        for n in names:
            n = n.rsplit("/", 1)[-1]
            buf = io.BytesIO()
            ftp.retrbinary(f"RETR {REAL}/{d}/{n}", buf.write)
            data = buf.getvalue()
            open(os.path.join(local, d, n), "wb").write(data)
            copied[(d, n)] = data
    print(f"read {len(copied)} files of the real saves -> {local}")
    dest = f"/data/GOWA/{bench}"
    for p in (dest, *(f"{dest}/{d}" for d in DIRS)):
        try:
            ftp.mkd(p)
        except ftplib.error_perm:
            pass
    bad = 0
    for (d, n), data in copied.items():
        ftp.storbinary(f"STOR {dest}/{d}/{n}", io.BytesIO(data))
        back = io.BytesIO()
        ftp.retrbinary(f"RETR {dest}/{d}/{n}", back.write)
        if back.getvalue() != data:
            bad += 1
            print(f"READBACK DIFFERS: {dest}/{d}/{n}")
    ftp.quit()
    fest = copied.get(("BCUS98232-PROFDATA-0", "DATFEST"))
    slot = int.from_bytes(fest[0x10:0x14], "big") if fest and len(fest) >= 0x14 else None
    print(f"uploaded to {dest}: {len(copied) - bad} files checked by readback, {bad} differ; newest slot DAT-{slot}")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
