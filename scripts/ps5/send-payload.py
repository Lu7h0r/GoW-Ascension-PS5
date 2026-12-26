"""Sends an ELF payload to a jailbroken PS5's ELF loader (the whole file over TCP, then close).

    py -3 scripts/ps5/send-payload.py <payload.elf> <console ip> [port=9021]
"""
import socket
import sys

path, host = sys.argv[1], sys.argv[2]
port = int(sys.argv[3]) if len(sys.argv) > 3 else 9021
data = open(path, "rb").read()
with socket.create_connection((host, port), timeout=30) as s:
    s.sendall(data)
    s.shutdown(socket.SHUT_WR)
    try:
        reply = s.recv(4096)
    except OSError:
        reply = b""
print(f"sent {len(data)} bytes to {host}:{port}" + (f"; reply: {reply[:200]!r}" if reply else ""))
