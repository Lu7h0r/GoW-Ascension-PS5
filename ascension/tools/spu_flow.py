"""Hand-linked SPU code as one flow: every subroutine copied to where it is called, every return a plain branch.

    python3 tools/spu_flow.py <image.bin> <its LS address> <out state.bin> --root NAME=ADDR ... [options]

tools/spu_region.py reads functions that follow the calling convention (link in r0, r2 to r79 the callee's to use). A policy
module does not: it links through any register (r0, r4, r5, r6, r8, r78), keeps links in the local store, jumps into the
middle of its own subroutines with a link of its choice, and falls from one into the next. This follows the code from a
root with the links known (a register or an absolute quadword that holds an address of the code) and writes what it finds
as new SPU code, at --at in an otherwise unchanged local store: one copy of a block for every set of links that a branch
after it uses. The state it writes (2,048 bytes of registers, the local store) is input for spu_region.py, with one root
an entry; the addresses of the new roots, and of the registers it took for itself, go to stdout.

  --root NAME=ADDR[:SLOT=LINK..]
                        an entry, and links that absolute quadwords hold there (for the caller to check)
  --exit ADDR=N         arriving there ends the flow with N in the exit register (whole quadword)
  --window ADDR=TO      at ADDR the code lets interrupts in for a moment and goes on at TO (an address, or rN: where that
                        register points): a call of the function at --hook instead
  --off ADDR            a branch that turns interrupts off and follows a window: off already
  --hook ADDR           that function (spu_region.py's --own)
  --cases ADDR=T,T,...  the targets of the indirect branch at ADDR (a table's), the likeliest first; compared one by one
  --first ADDR          where the code starts (the image: its variables before it); a number below is no link
  --quiet ADDR          a slot (absolute quadword) an interrupt may change: not known after a window
"""
import os, sys, struct, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from spu_region import decode

NOFALL = ('br', 'bi', 'stop', 'stopd', 'iret')


def ri16(op9, imm, rt): return op9 << 23 | (imm & 0xFFFF) << 7 | rt
def ri10(op8, imm, ra, rt): return op8 << 24 | (imm & 0x3FF) << 14 | ra << 7 | rt
def ri7(op11, imm, ra, rt): return op11 << 21 | (imm & 0x7F) << 14 | ra << 7 | rt
def ila(rt, v): return 0x21 << 25 | (v & 0x3FFFF) << 7 | rt


class Flow:
    def __init__(s, ls, lo, hi):
        s.ls = ls; s.lo = lo; s.hi = hi; s.first = lo; s.exits = {}; s.windows = {}; s.cases = {}; s.quiet = set(); s.off = set(); s.blocks = {}; s.used = set()

    def code(s, v): return s.first <= v < s.hi and not v & 3

    def ins(s, a):
        if not s.lo <= a < s.hi: raise SystemExit('the flow leaves the code at %X' % a)
        i = decode(s.ls, a); s.used.update(i.src); s.used.add(i.rt); return i

    def leaders(s, roots):
        """every address some branch or link in the code goes to: blocks end before them"""
        L = set(roots) | set(s.exits) | set(s.windows)
        for a in range(s.lo, s.hi, 4):
            w = struct.unpack_from('>I', s.ls, a)[0]
            if w >> 23 in (0x40, 0x42, 0x44, 0x46, 0x64, 0x66):
                d = (w >> 7 & 0xFFFF); d -= (d & 0x8000) << 1; L.add((a + 4 * d) & 0x3FFFC)
            if w >> 25 == 0x21 and s.code(w >> 7 & 0x3FFFF): L.add(w >> 7 & 0x3FFFF)
            for t in s.cases.get(a, ()): L.add(t)
        return L

    def block(s, key):
        """[(what, ...)] of one block, its successors [(pc, env)] in the order its last entries name them, and where the known
        links come from: dfn[loc] = None (made here) or the place at the block's start"""
        pc, env = key; env = dict(env); org = {l: l for l in env}; out = []; use = set(); a = pc
        def want(l):
            if org.get(l) is not None: use.add(org[l])
        def go(t): return (t, frozenset(env.items())), dict(org)
        while True:
            if a in s.exits: return out + [('exit', s.exits[a])], [], use
            if a in s.windows:
                t = s.windows[a]
                for q in list(env):
                    if q in s.quiet: del env[q]; org.pop(q)
                if isinstance(t, str):
                    r = int(t[1:]); want(r)
                    if r not in env: raise SystemExit('the window at %X: r%d is not known' % (a, r))
                    t = env[r]
                return out + [('window',), ('goto',)], [go(t)], use
            if a != pc and a in s.L: return out + [('goto',)], [go(a)], use
            i = s.ins(a); op = i.op; r = i.rt
            if op == 'nop': a += 4; continue
            if op == 'br': return out + [('goto',)], [go(i.tgt)], use
            if op == 'brsl':
                env[r] = a + 4; org[r] = None; out += [('raw', ila(r, a + 4)), ('raw', ri7(0x1FF, 12, r, r))]
                return out + [('goto',)], [go(i.tgt)], use
            if op in ('brz', 'brnz', 'brhz', 'brhnz'):
                return out + [('if', op, i.src[0]), ('goto',)], [go(i.tgt), go(a + 4)], use
            if op in ('bi', 'biz', 'binz', 'bihz', 'bihnz'):
                if i.note and a not in s.off: raise SystemExit('an interrupt switch at %X that is no window' % a)
                x = i.src[-1]
                if x in env:
                    want(x); t = env.pop(x); o0 = org.pop(x)     # a link is used once
                    if op == 'bi': return out + [('goto',)], [go(t)], use
                    return out + [('if', {'biz': 'brz', 'binz': 'brnz', 'bihz': 'brhz', 'bihnz': 'brhnz'}[op], i.src[0]), ('goto',)], [go(t), ((a + 4, frozenset([*env.items(), (x, t)])), {**org, x: o0})], use
                if op != 'bi' or a not in s.cases: raise SystemExit('the branch at %X goes to r%d, not known here (block %X, links %s)' % (a, x, pc, {k: hex(v) for k, v in env.items()}))
                T = s.cases[a]; return out + [('case', x, T), ('goto',)], [go(t) for t in T], use
            if op in ('bisl', 'stop', 'stopd', 'iret') and op != 'bisl': raise SystemExit('%s at %X' % (op, a))
            w = i.raw
            if w is None: w = struct.unpack_from('>I', s.ls, a)[0]
            w = struct.unpack_from('>I', s.ls, a)[0]
            if w >> 23 in (0x67, 0x47):   # lqr, stqr: relative to here
                w = ri16(0x61 if w >> 23 == 0x67 else 0x41, i.imm >> 2, w & 127)
            if op in ('stqa', 'stqr'):
                l = ('m', i.imm & 0x3FFF0); q = i.src[0]; env.pop(l, 0); org.pop(l, 0)
                if q in env: env[l] = env[q]; org[l] = org[q]
            v = o = None
            if op in ('il', 'ila') and s.code(i.imm): v = i.imm
            elif op in ('lqa', 'lqr') and ('m', i.imm & 0x3FFF0) in env: l = ('m', i.imm & 0x3FFF0); v = env.pop(l); o = org.pop(l)
            elif op in ('ori', 'ai', 'rotqbyi', 'shlqbyi', 'rotqmbyi') and i.imm == 0 and i.src[0] in env: v = env[i.src[0]]; o = org[i.src[0]]
            if op == 'bisl':
                out.append(('call', a, w))
                for q in [k for k in env if not isinstance(k, tuple) and (k < 80)]: del env[q]; org.pop(q)
                a += 4; return out + [('goto',)], [go(a)], use
            if r is not None and op not in ('stqa', 'stqr'):
                env.pop(r, 0); org.pop(r, 0)
                if v is not None: env[r] = v; org[r] = o
            out.append(('raw', w)); a += 4

    def run(s, roots, at, hook):
        s.L = s.leaders(roots.values()); B = {}; work = [(a, s.given.get(n, frozenset())) for n, a in roots.items()]
        while work:
            k = work.pop()
            if k in B: continue
            out, su, use = s.block(k); B[k] = (out, su, use); work += [q[0] for q in su]
            if len(B) > 60000: raise SystemExit('too many blocks')
        # the links a block and what follows it use, as places at the block's start
        need = {k: set(b[2]) for k, b in B.items()}; pred = collections.defaultdict(set)
        for k, b in B.items():
            for q, _ in b[1]: pred[q].add(k)
        work = list(B)
        while work:
            k = work.pop(); n = set(need[k])
            for q, org in B[k][1]:
                for l in need[q]:
                    if org.get(l) is not None: n.add(org[l])
            if n != need[k]: need[k] = n; work += pred[k]
        canon = lambda k: (k[0], frozenset((l, v) for l, v in k[1] if l in need[k]))
        C = {}
        for k in B: C.setdefault(canon(k), k)
        s.nfull = len(B); s.n = len(C)
        free = [r for r in range(79, 1, -1) if r not in s.used]
        if len(free) < 3: raise SystemExit('no free registers')
        s.rlink, s.rcode, s.rcmp = free[:3]
        # layout: from each root, straight on where that is not placed yet
        pos = {}; code = []; fix = []
        def emit(w): code.append(w)
        R = {}
        for name, a in roots.items():
            R[name] = at + 4 * len(code); emit(ri10(0x04, 0, 0, s.rlink))   # ori rlink, r0, 0
            st = [canon((a, s.given.get(name, frozenset())))]; first = True
            while st:
                k = st.pop()
                if k in pos:
                    if first: fix.append((len(code), 0x64, 0, k)); emit(0)
                    first = False; continue
                first = False
                while True:
                    pos[k] = len(code); out, su, _ = B[C[k]]; T = [canon(q[0]) for q in su]; nxt = None
                    for o in out:
                        if o[0] == 'raw': emit(o[1])
                        elif o[0] == 'call': s.calls.append((o[1], at + 4 * len(code))); emit(o[2])
                        elif o[0] == 'window': fix.append((len(code), 0x66, 0, hook)); emit(0)
                        elif o[0] == 'if': fix.append((len(code), {'brz': 0x40, 'brnz': 0x42, 'brhz': 0x44, 'brhnz': 0x46}[o[1]], o[2], T[0])); emit(0); st.append(T[0])
                        elif o[0] == 'case':
                            for j, t in enumerate(o[2][:-1]):
                                emit(ila(s.rcmp, t)); emit(0x3C0 << 21 | s.rcmp << 14 | o[1] << 7 | s.rcmp)   # ceq
                                fix.append((len(code), 0x42, s.rcmp, T[j])); emit(0); st.append(T[j])
                        elif o[0] == 'exit': emit(ri16(0x81, o[1], s.rcode)); emit(0x1A8 << 21 | s.rlink << 7)
                        elif o[0] == 'goto': nxt = T[-1]
                    if nxt is None: break
                    if nxt in pos: fix.append((len(code), 0x64, 0, nxt)); emit(0); break
                    k = nxt
        for j, op, rt, t in fix:
            d = (t - at) // 4 - j if isinstance(t, int) else pos[t] - j
            if not -32768 <= d < 32768: raise SystemExit('too far')
            code[j] = ri16(op, d, rt)
        s.pcs = {at + 4 * p: k[0] for k, p in pos.items()}
        return R, code


def main():
    v = sys.argv[1:]; img = open(v[0], 'rb').read(); base = int(v[1], 16); out = v[2]; at = 0x10000; hook = None; roots = {}; ls = bytearray(1 << 18); ls[base:base + len(img)] = img
    F = Flow(ls, base, base + len(img)); F.calls = []; F.given = {}; k = 3; mp = None
    while k < len(v):
        o, x = v[k], v[k + 1]; k += 2
        if o == '--root': n, a = x.split('=', 1); a, *g = a.split(':'); roots[n] = int(a, 16); F.given[n] = frozenset((('m', int(q.split('=')[0], 16)), int(q.split('=')[1], 16)) for q in g)
        elif o == '--exit': a, n = x.split('='); F.exits[int(a, 16)] = int(n)
        elif o == '--window': a, t = x.split('='); F.windows[int(a, 16)] = t if t[0] == 'r' else int(t, 16)
        elif o == '--cases': a, t = x.split('='); F.cases[int(a, 16)] = [int(q, 16) for q in t.split(',')]
        elif o == '--quiet': F.quiet.add(('m', int(x, 16)))
        elif o == '--first': F.first = int(x, 16)
        elif o == '--off': F.off.add(int(x, 16))
        elif o == '--hook': hook = int(x, 16)
        elif o == '--at': at = int(x, 16)
        elif o == '--map': mp = x
        else: raise SystemExit('? ' + o)
    R, code = F.run(roots, at, hook); struct.pack_into('>%dI' % len(code), ls, at, *code)
    if hook: struct.pack_into('>2I', ls, hook, 0x1A8 << 21, 0x1A8 << 21)   # bi r0
    open(out, 'wb').write(bytes(2048) + ls)
    if mp: open(mp, 'w').write(''.join('%X %X\n' % q for q in sorted(F.pcs.items())))
    print(' '.join('%s=%X' % q for q in R.items()), 'code=%d' % F.rcode, 'calls=' + ','.join('%X:%X' % q for q in F.calls), 'end=%X' % (at + 4 * len(code)))
    print('%d blocks (%d with every link kept), %d instructions; r%d the return, r%d compares' % (F.n, F.nfull, len(code), F.rlink, F.rcmp), file=sys.stderr)


if __name__ == '__main__': main()
