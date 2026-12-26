"""Captures a PS5's klog (klogsrv, port 3232) into a file for a while, reconnecting if the connection drops.

    py -3 scripts/ps5/klog-capture.py <console ip> <out file> [seconds=600] [port=3232]
"""
import socket
import sys
import time

host, out = sys.argv[1], sys.argv[2]
seconds = float(sys.argv[3]) if len(sys.argv) > 3 else 600
port = int(sys.argv[4]) if len(sys.argv) > 4 else 3232
end = time.time() + seconds
total = 0
with open(out, "ab", buffering=0) as f:
    while time.time() < end:
        try:
            s = socket.create_connection((host, port), timeout=5)
        except OSError as e:
            f.write(f"\n[capture] connect failed: {e}\n".encode())
            time.sleep(2)
            continue
        f.write(f"\n[capture] connected {time.strftime('%H:%M:%S')}\n".encode())
        s.settimeout(1.0)
        while time.time() < end:
            try:
                chunk = s.recv(65536)
            except socket.timeout:
                continue
            except OSError:
                break
            if not chunk:
                break
            f.write(chunk)
            total += len(chunk)
        s.close()
print(f"klog: {total} bytes into {out}")
