"""rj_cov.py <coverage file> <header made by tools/spu_region.py>: the header's blocks that the tests ran, by function.
The file: one or more maps of 65,536 bytes, one byte an instruction word of the local store (RGN_COV in the tests)."""
import re, sys

d = open(sys.argv[1], 'rb').read(); N = 0x10000; ran = bytearray(N)
for o in range(0, len(d), N):
    for i, x in enumerate(d[o:o + N]):
        if x: ran[i] = 1
fn = None; T = {}
for l in open(sys.argv[2]):
    m = re.match(r'static .*?\b\w+_([0-9A-F]{5})\(.*\)$', l)
    if m: fn = m[1]
    for a in re.findall(r'RGN_COV\(0x([0-9A-F]+)\)', l): T.setdefault(fn, []).append(int(a, 16))
n = sum(map(len, T.values())); k = sum(ran[a >> 2] for v in T.values() for a in v)
print('blocks run: %d of %d, functions %d of %d; not all of:' % (k, n, sum(any(ran[a >> 2] for a in v) for v in T.values()), len(T)),
      ' '.join('%s %d/%d' % (f, sum(ran[a >> 2] for a in v), len(v)) for f, v in sorted(T.items(), key=lambda x: -len(x[1])) if not all(ran[a >> 2] for a in v)))
