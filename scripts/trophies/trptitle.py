"""trptitle.py: a PS5 profile's record of one trophy set (/user/home/<user>/trophy2/nobackup/data/<SET>/TRPTITLE.DAT). Layout read from
real files of the console (2026-12-26): 0x40-byte header 'T2PD' (u32 number of blocks at 0x24), then blocks of 0x400 bytes, each
followed by its SHA-256 (all zero for an all-zero block). The blocks joined = one stream: 'T2TD', u32 number of tables at 8, 0x20-byte
table entries from 0x30 (type, size, 1, count, u64 offset), records of size + 0x10 bytes (type, size, u32 index, 0, data)."""
import struct, hashlib, glob, os, sys
u32 = lambda b, o: struct.unpack('>I', b[o:o + 4])[0]
u64 = lambda b, o: struct.unpack('>Q', b[o:o + 8])[0]
def load(d):
    assert d[:4] == b'T2PD' and (len(d) - 0x40) % 0x420 == 0
    n = (len(d) - 0x40) // 0x420; assert u32(d, 0x24) == n, (u32(d, 0x24), n)
    s = b''
    for i in range(n):
        b = d[0x40 + i * 0x420:][:0x420]; assert b[0x400:] == hashlib.sha256(b[:0x400]).digest() or not any(b), 'block %d' % i   # an empty block: zero or the SHA of zeros
        s += b[:0x400]
    return d[:0x40], bytearray(s)
def save(head, s):
    s = bytes(s) + bytes(-len(s) % 0x400); h = bytearray(head); struct.pack_into('>I', h, 0x24, len(s) // 0x400); o = bytes(h)
    for i in range(0, len(s), 0x400):
        b = s[i:i + 0x400]; o += b + (hashlib.sha256(b).digest() if any(b) else bytes(32))
    return o
def tables(s):
    assert s[:4] == b'T2TD'; T = {}
    for i in range(u32(s, 8)):
        e = 0x30 + i * 0x20; T[u32(s, e)] = dict(size=u32(s, e + 4), a=u32(s, e + 8), count=u32(s, e + 12), off=u64(s, e + 16))
    return T
def rec(T, t, i=0): return T[t]['off'] + i * (T[t]['size'] + 0x10)
def mask(b, o, n=128): return [i for i in range(n) if b[o + i // 8] >> (i % 8) & 1]
if __name__ == '__main__':
    ok = 0; shapes = {}
    for p in sorted(glob.glob(sys.argv[1] + '/*/TRPTITLE.DAT')):
        d = open(p, 'rb').read(); h, s = load(d); T = tables(s); ok += 1; same = save(h, s) == d; diff = 0 if same else sum(x != y for x, y in zip(save(h, s), d)); assert diff <= 32, (p, diff)
        for t, v in T.items():
            for i in range(v['count']): assert (u32(s, rec(T, t, i)), u32(s, rec(T, t, i) + 4)) == (t, v['size']), (p, hex(t), i)
        end = max(rec(T, t, v['count']) for t, v in T.items()); assert not any(s[end:])
        shapes.setdefault(tuple((hex(t), v['size'], v['a'], v['count'] if t not in (0x500, 0x800) else 'n') for t, v in T.items()), []).append(os.path.basename(os.path.dirname(p)))
    print(ok, 'real files: read, checked and written back (an empty block may keep the SHA of zeros)'); [print(k, len(v)) for k, v in shapes.items()]
