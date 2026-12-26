"""check_make.py <test_record exe (WSL path)> <data folder of a backup> <set.json> <TROPHY.UCP> <SET>: makes the record from every real
record as the model, with some trophies earned, and checks each one with trptitle.py (written apart from the C code)."""
import sys, os, glob, json, subprocess, tempfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from trptitle import *
exe, D, sj, ucp, SET = sys.argv[1:6]; T0 = json.load(open(sj, encoding='utf-8')); G = dict(P=1, G=2, S=3, B=4); now = 1798236000
earn = {2: 1796068027, 7: 1796233829, 35: 1796288495, 0: 1796288496}; n = len(T0); tick = lambda u: (u + 62135596800) * 10**6
args = ['%d:%d:%d:%d' % (t['id'], G[t['grade']], t['hidden'], earn.get(t['id'], 0)) for t in T0]; done = 0
REAL = {True: set(), False: set()}   # the fixed part of every real trophy entry: platinum / others
for p in glob.glob(D + '/*/TRPTITLE.DAT'):
    s = load(open(p, 'rb').read())[1]; T = tables(s)
    for i in range(T[0x500]['count']): r = s[rec(T, 0x500, i):]; REAL[u32(r, 0x14) == 1].add(bytes(r[0x1c:0x50]))
for p in sorted(glob.glob(D + '/*/TRPTITLE.DAT')):
    o = tempfile.mktemp(); r = subprocess.run([exe, 'make', p, ucp, SET, o, str(now)] + args, capture_output=True, text=True); assert r.returncode == 0 and r.stdout == '4 new\n', (p, r)
    h, s = load(open(o, 'rb').read()); T = tables(s); dh, ds = load(open(p, 'rb').read()); DT = tables(ds); g = lambda t, i=0: s[rec(T, t, i):][:T[t]['size'] + 0x10]; dg = lambda t, i=0: ds[rec(DT, t, i):][:DT[t]['size'] + 0x10]
    donor = os.path.basename(os.path.dirname(p)).encode(); assert donor not in s, 'the model\'s number is left in it'
    assert g(1) == dg(1) and g(2)[0x30:] == dg(2)[0x30:] and g(0x100)[0x10:0x24] == open(ucp, 'rb').read(0x30)[0x1c:]
    r3 = g(0x300); assert r3[0x10:0x1c] == r3[0xc0:0xcc] == SET.encode() and r3[0x20:0xc0] == dg(0x300)[0x20:0xc0]
    assert bytes(r3[0xe0:0x100]) == bytes.fromhex('00010000 00010000 00000001 00000000 00010001 00000001 00000000 00000000') and not any(r3[0x1c:0x20]) and not any(r3[0xcc:0xe0]) and not any(r3[0x400:])
    six = g(0x600); at = [u64(six, k) for k in (0x10, 0x20, 0x28, 0x30, 0x38, 0x50, 0x58, 0x60)]; reg = tick(min(earn.values()))
    assert at == [reg] * 3 + [tick(now)] * 2 + [tick(max(earn.values()))] * 3 and u64(g(2), 0x18) == reg and u64(g(2), 0x20) == u64(g(2), 0x28) == tick(now), at
    dsix = dg(0x600); assert all(u64(dsix, k) for k in (0x30, 0x38, 0x50, 0x58, 0x60)) and u64(dsix, 0x30) >= u64(dsix, 0x20) and u64(dsix, 0x50) >= u64(dsix, 0x70), 'the real ones'
    ids = lambda f: [t['id'] for t in T0 if f(t)]
    assert mask(r3, 0x100) == ids(lambda t: 1) == mask(g(0x400), 0x20) and mask(r3, 0x180) == ids(lambda t: t['hidden'])
    for k, v in G.items(): assert mask(r3, 0x180 + 0x80 * v) == ids(lambda t: t['grade'] == k)
    E = sorted(earn); assert mask(g(0x600), 0x80) == E == mask(g(0x700), 0x40) and u64(g(0x600), 0x70) == u64(g(0x700), 0x20) == tick(max(earn.values()))
    for t in T0:
        a, b, i = g(0x500, t['id']), g(0x800, t['id']), t['id']
        assert bytes(a[0x1c:0x50]) in REAL[i == 0] and not any(a[0xd0:]), (p, i, a[0x1c:0x50].hex())
        assert (u32(b, 0x14), u64(b, 0x20)) == ((1, tick(earn[i])) if i in earn else (0, 0)) and u64(b, 0x30) == u64(b, 0x20)
        assert b[0x40:0x50] == (a[0x40:0x50] if i in earn and i else bytes(16))
    # twice the same = nothing new; one more = one new, the first times stay
    q = tempfile.mktemp(); r = subprocess.run([exe, 'earn', o, SET, q, str(now + 9)] + args, capture_output=True, text=True); assert r.stdout == '0 new\n' and open(q, 'rb').read() == open(o, 'rb').read()
    more = [a if not a.startswith('5:') else a.rsplit(':', 1)[0] + ':%d' % (now + 5) for a in args]; r = subprocess.run([exe, 'earn', o, SET, q, str(now + 9)] + more, capture_output=True, text=True); assert r.stdout == '1 new\n', r
    h, s = load(open(q, 'rb').read()); assert mask(s[rec(T, 0x600):], 0x80) == sorted(E + [5]); os.remove(o); os.remove(q); done += 1
print(done, 'records made from', done, 'models: every field as in the real files')
