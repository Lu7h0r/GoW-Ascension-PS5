#!/usr/bin/env python3
"""Copies folders of /data/GOWA from one console to another over their FTP servers (GoldHEN, port 2121), through
this PC: the saves and the game's own data (hdd0, hdd1, gamedata) and the shader caches (d3dcompile, scratch), when
the game moves to another console. The game files (game/) go from this PC with scripts/upload-game.py instead.

    py -3 scripts/copy-console-data.py --src <ip> --dst <ip> hdd0 hdd1 gamedata d3dcompile scratch
    py -3 scripts/copy-console-data.py --src <ip> --dst <ip> --dry hdd0     # sizes only

A file already on the destination with the same size is skipped (an interrupted copy resumes). Sizes come from LIST
(GoldHEN's SIZE reply wraps at 4 GiB). Run it from Windows (ps4-kit's scripts/upload.sh says why).
"""
import argparse
import ftplib
import io
import posixpath
import sys


def listing(ftp, path):
    """[(name, is_dir, size)] of a remote folder ([] if it does not exist)."""
    lines = []
    try:
        ftp.retrlines("LIST " + path, lines.append)
    except ftplib.error_perm:
        return []
    out = []
    for line in lines:
        parts = line.split(None, 8)
        if len(parts) < 9 or parts[8] in (".", ".."):
            continue
        try:
            size = int(parts[4])
        except ValueError:
            size = 0
        out.append((parts[8], line.startswith("d"), size))
    return out


def walk(ftp, root):
    """(relative path, size) of every file under root."""
    stack = [""]
    while stack:
        rel = stack.pop()
        for name, is_dir, size in listing(ftp, posixpath.join(root, rel) if rel else root):
            r = posixpath.join(rel, name) if rel else name
            if is_dir:
                stack.append(r)
            else:
                yield r, size


def ensure_dir(ftp, path, made):
    parts = path.strip("/").split("/")
    cur = ""
    for p in parts:
        cur += "/" + p
        if cur in made:
            continue
        try:
            ftp.mkd(cur)
        except ftplib.error_perm:
            pass   # exists
        made.add(cur)


def connect(host, port):
    ftp = ftplib.FTP()
    ftp.connect(host, port, timeout=60)
    ftp.login()
    ftp.set_pasv(True)
    return ftp


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folders", nargs="+", help="folders under --base to copy")
    ap.add_argument("--src", required=True)
    ap.add_argument("--dst", required=True)
    ap.add_argument("--port", type=int, default=2121)
    ap.add_argument("--base", default="/data/GOWA")
    ap.add_argument("--dry", action="store_true", help="only count the files and bytes")
    a = ap.parse_args()
    src = connect(a.src, a.port)
    dst = None if a.dry else connect(a.dst, a.port)
    made = set()
    total_n = total_b = copied_n = copied_b = skipped = 0
    for folder in a.folders:
        root = posixpath.join(a.base, folder)
        files = list(walk(src, root))
        n, b = len(files), sum(s for _, s in files)
        total_n += n
        total_b += b
        print("%s: %d files, %.1f MB" % (root, n, b / 1e6), flush=True)
        if a.dry:
            continue
        have = {}
        for rel, size in files:
            d = posixpath.dirname(posixpath.join(root, rel))
            if d not in have:
                have[d] = {nm: sz for nm, isd, sz in listing(dst, d) if not isd}
            if have[d].get(posixpath.basename(rel)) == size:
                skipped += 1
                continue
            buf = io.BytesIO()
            src.retrbinary("RETR " + posixpath.join(root, rel), buf.write)
            if buf.tell() != size:
                print("  ! %s: read %d of %d bytes, not copied" % (rel, buf.tell(), size), flush=True)
                continue
            ensure_dir(dst, d, made)
            buf.seek(0)
            dst.storbinary("STOR " + posixpath.join(root, rel), buf)
            copied_n += 1
            copied_b += size
    print("%s: %d files, %.1f MB in all; copied %d (%.1f MB), already there %d"
          % ("counted" if a.dry else "done", total_n, total_b / 1e6, copied_n, copied_b / 1e6, skipped))
    src.quit()
    if dst:
        dst.quit()


if __name__ == "__main__":
    sys.exit(main())
