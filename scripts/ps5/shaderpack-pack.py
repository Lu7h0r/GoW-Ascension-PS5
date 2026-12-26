"""shaderpack-pack.py <out.pack> <folder with *.dxbc> ...: one pack (d3dcompile-helper.py's format) of several folders; an earlier
folder wins. Checks every file, then reads the pack back."""
import os, struct, sys
FILE = struct.Struct("<IBBHIIQQ"); ENT = struct.Struct("<QQII"); E = {}; bad = 0
for d in sys.argv[2:]:
    for e in os.scandir(d):
        if not e.name.endswith(".dxbc"): continue
        k = int(e.name[:16], 16)
        if k in E: continue
        b = open(e.path, "rb").read(); m, v, c, _, n, _, key, chk = FILE.unpack_from(b, 0)
        if m != 0x42584450 or v != 1 or c != ord("M") or key != k or len(b) != FILE.size + n or b[FILE.size:FILE.size + 4] != b"DXBC": bad += 1; continue
        E[k] = (chk, b[FILE.size:])
K = sorted(E); at = 16 + ENT.size * len(K); idx = bytearray(); out = sys.argv[1]; tmp = out + ".tmp"; pos = []
for k in K:
    at += -at % 16; pos.append(at); idx += ENT.pack(k, E[k][0], at, len(E[k][1])); at += len(E[k][1])
with open(tmp, "wb") as f:
    f.write(b"PDXBPAK1" + struct.pack("<II", len(K), 0) + idx)
    for k, p in zip(K, pos): f.write(b"\0" * (p - f.tell())); f.write(E[k][1])
r = open(tmp, "rb").read(); n = struct.unpack_from("<I", r, 8)[0]; ok = n == len(K)
for i in range(n):
    k, c, o, s = ENT.unpack_from(r, 16 + 24 * i); ok = ok and E[k] == (c, r[o:o + s])
if not ok: sys.exit("the pack does not read back")
os.replace(tmp, out); print(len(K), "shaders,", len(r) >> 20, "MiB, left out", bad, "->", out, "(read back identical)")
