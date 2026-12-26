"""Uploads a PS5 title folder to the console's /data/homebrew/<TITLE_ID>/ over FTP, the way PS5_Vulkan's deploy does:
each file under a hidden .upload name, renamed into place once complete, eboot.bin and then sce_sys/param.json last.

    py -3 scripts/ps5/ftp-deploy.py <title folder> <console ip> [port=2121] [remote parent=/data/homebrew]
"""
import ftplib
import os
import sys

src = os.path.abspath(sys.argv[1])
host = sys.argv[2]
port = int(sys.argv[3]) if len(sys.argv) > 3 else 2121
parent = sys.argv[4] if len(sys.argv) > 4 else "/data/homebrew"
title = os.path.basename(src.rstrip("\\/"))
dest = f"{parent}/{title}"

files = []
for root, _, names in os.walk(src):
    for n in names:
        full = os.path.join(root, n)
        files.append(os.path.relpath(full, src).replace("\\", "/"))
last = [f for f in ("eboot.bin", "sce_sys/param.json") if f in files]
files = sorted(f for f in files if f not in last) + last

ftp = ftplib.FTP()
ftp.connect(host, port, timeout=60)
ftp.login()


def mkdirs(path):
    cur = ""
    for part in path.strip("/").split("/"):
        cur += "/" + part
        try:
            ftp.mkd(cur)
        except ftplib.error_perm:
            pass


mkdirs(dest)
total = 0
for rel in files:
    remote = f"{dest}/{rel}"
    mkdirs(os.path.dirname(remote))
    tmp = f"{os.path.dirname(remote)}/.{os.path.basename(remote)}.upload"
    with open(os.path.join(src, rel), "rb") as f:
        ftp.storbinary(f"STOR {tmp}", f, blocksize=1 << 20)
    try:
        ftp.delete(remote)
    except ftplib.error_perm:
        pass
    ftp.rename(tmp, remote)
    size = os.path.getsize(os.path.join(src, rel))
    total += size
    mode = ""
    # Executables need the execute bit: an FTP upload lands as 0666, and the PS5 then refuses to exec eboot.bin
    # (processSpawn 0x80aa001a errno=13 in klog; leolobato/playden-ps5#590)
    if rel == "eboot.bin" or rel.endswith((".elf", ".prx", ".sprx", ".self")):
        try:
            ftp.sendcmd(f"SITE CHMOD 755 {remote}")
            mode = ", 755"
        except ftplib.all_errors as e:
            mode = f", CHMOD FAILED: {e}"
    print(f"  {rel} ({size} bytes{mode})")
names = ftp.nlst(dest)
ftp.quit()
print(f"{title}: {len(files)} files, {total} bytes -> {host}:{port}{dest} ({len(names)} entries there)")
