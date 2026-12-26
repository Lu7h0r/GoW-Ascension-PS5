"""Sets the mode of files already on a PS5 over FTP (SITE CHMOD), and lists them afterwards.

    py -3 scripts/ps5/ftp-chmod.py <console ip> <port> <mode> <remote path> [<remote path> ...]
"""
import ftplib
import os
import sys

host, port, mode = sys.argv[1], int(sys.argv[2]), sys.argv[3]
ftp = ftplib.FTP()
ftp.connect(host, port, timeout=30)
ftp.login()
for path in sys.argv[4:]:
    try:
        print(f"{path}: {ftp.sendcmd(f'SITE CHMOD {mode} {path}')}")
    except ftplib.all_errors as e:
        print(f"{path}: CHMOD FAILED: {e}")
    lines = []
    ftp.retrlines(f"LIST {os.path.dirname(path)}", lines.append)
    for line in lines:
        if line.endswith(" " + os.path.basename(path)):
            print("   ", line)
ftp.quit()
