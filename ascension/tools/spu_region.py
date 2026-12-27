"""One lifted SPU function with all it calls, translated again as one block of C on plain variables.

    python3 tools/spu_region.py <state.bin> <root>[,<root>...] <prefix> [options] > header.h

Addresses are hex, registers decimal. An option with an ADDR may be given again for other addresses.

  the root
    --out 3,...           registers the root gives back (whole); "" for none
    --args 3,4            the root's arguments. The other registers it reads on entry (2 to 79) hold leftovers there: hand
                          pipelined loops work on them in their first pass and drop the result. They are taken as 0,
                          and so is what the functions inside find in 2 and 11 to 79 (checked by the tests, not here)
    --left 3F800000       another word for the leftovers than 0 (a first pass that takes 1/0 is slow with --batch)
    --consts A-B          the module's constant quadwords: a load there (lqr) is built in, and the native checks them
    --lqa                 loads by absolute address in that range are built in as well
    --self r,r..          the root calls itself (a sort): its registers. Such a call runs the lifted function, whose hook
                          has the native at its entry again

  branches
    --jump ADDR=T,T,...   an indirect jump's targets (a switch). Not needed for a computed branch (below)
    --tails               a branch to a function of the block (one it calls somewhere) is a call and a return
    --tail ADDR=T         the br at ADDR alone is one, to the function T

  functions left to the lifted code. Their registers go through the context; those from 80 on may be among them, for hooks
  and functions that read the caller's: the root puts them back
    --ext ADDR=3,4,...    the function at ADDR, and its argument registers. It runs without interrupts (rgn_lifted)
    --direct ADDR=3,4,... the same, called by its C name, as the lifted code calls it (rgn_direct): its natives' hooks run,
                          a pending interrupt may be taken in it
    --lift PREFIX         with --direct: the C names of the lifted functions, before the eight digits
    --test-putback        the tests' functions (RGN_TEST) put those registers, r0 and r1 back too, not the root alone

  calls through a register (bisl). What the tool can follow (a function out of a table of constants) needs no option
    --icall ADDR[,ADDR..]=r,r..[:FN,FN..]
                          the call at ADDR (or a bi there that is a tail call), the registers it takes, and functions it is
                          known to go to: those are translated and called in a switch. Any other runs as with --ext
    --idirect ADDR[,ADDR..]=r,r..[:FN,FN..]
                          the same, but any other through the runtime (rgn_icall), as with --direct
    --ext reg=r,r..       every other such call, as with --ext
    --guess ADDR=FN       with --ext reg: the call at ADDR goes to the function FN as a rule: a C call when the register
                          says so, else as --ext reg

  by hand (functions in a header included before)
    --own ADDR            a function: static void <prefix>_<addr>(...)
    --entry ADDR=NAME     void or int NAME(spu_context*), called where the function ADDR begins
    --hand ADDR=NAME[!]>TO:34s,37v:41v,43s
                          a loop by hand. ADDR: a loop's head; on the way into it (not at its back edges) the block calls
                          int NAME(ctx, ls, <the registers it reads>, <pointers to those it changes>) (s: the preferred
                          word, uint32_t; v: all of it, __m128i). 1: the whole loop is done, on at TO (checked here: all
                          that is read from there on is one of the changed registers or was there before the loop); 0:
                          some passes are done or none (the changed registers are those of the loop's head) and the loop
                          as translated does the rest. NAME!: all passes or none, so registers not named may change in
                          the loop. ADDR may be a block that is no loop's head as well, on every way into it: the
                          registers it changes are those of TO, set for 1 only
    --step ADDR=NAME:r..[:r..]
                          at the head of the block at ADDR, each time: NAME(ctx, ls, in.., &out..), which gives the
                          registers named second new values (a loop's counters, some passes on); registers as in --hand

  the float operations (without these: one helper of spu_helpers.h each, with its test for a result that is no plain number)
    --lanes               where some words of a result are never read, only the others are tested (rgn_fa .., spu_region.h).
                          Without it such a word sends the op the slow way
    --batch               operations in runs with one range test each run (batch() below), and shorter forms of a shufb of
                          one register and of the conversions from integers

    -v                    what goes in and out of each function, to stderr

<state.bin>: a saved state, 2,048 bytes of registers and the local store; only the module's code and constants are
read. The header needs host/spu/spu_region.h and is for a hook of kind "entrada" (tools/edge_hooks.py): <prefix>_run.
With several roots the functions they share are there once; there is a <prefix>_run_<root> each and one
<prefix>_consts(ls) (the constants are as built in) that the caller has to ask.

What is made with it, with the command lines (REGEN=1 of each makes the headers again and compares: after a change of this
file all of them must come out the same): edge_gowa/tests/run_rj11.sh (rj11_batch.h), run_rjobs.sh (rj_main.h),
run_gj.sh (gj_vm.h, mp_mesh.h), run_jnt.sh (jnt_step.h), run_rj9_job.sh (rj9_job.h), run_w2_sort.sh (w2_sort.h),
run_edge_rgn.sh (edge_rgn.h).

The lifter translates instruction by instruction: every scalar load is a quadword read and a rotate, every scalar store
a read, an insert and a write of the quadword (a chain of 16-byte loads and stores of the same place), every register a
slot of the context, every call and every interrupt switch a step of the runtime. This reads the same instructions and
writes the same work without those:

  values      each function in SSA form; for every value the bytes that are read of it later (through the calls too).
              A value of which only the preferred word is read is a uint32_t, any other an __m128i as in the lifted code
              (word 0 = host lane 0) made by the same helper (spu_helpers.h): the float operations are the lifted ones
  loads       a quadword of which only scalars are taken: those scalars are read, where the quadword was read
  stores      a quadword stored back with elements inserted into what was there: those elements are written, where the
              quadword was written ("what was there": the same address, read or written before in the same block, no
              transfer or call between). Stores to other addresses between them would be marked RGN_ELSEWHERE, and a
              build with RGN_CHECK tests them
  calls       C calls; what goes in and out is what is read
  saves       a callee's saves of the caller's registers in its frame, and their reloads, are gone (the frame is dead
              at its return); registers it gives back unchanged are not touched
  channels    the same writes and reads in the same order
  interrupts  the "disable / enable" branches write int_enable. A pending interrupt is not taken inside (the registers are
              not in the context) but at a transfer of the lifted code after it, as with every native
  computed    a "bi" whose register can only hold addresses of the code (ila), chosen by compares (selb) or on different
  branches    ways here, or the return address: the way loops end in hand-scheduled code. Followed back in the SSA form
              and made into an if or a switch. The same for "bisl" (a function from a table of constants: --lqa).
              Anything else in the register stops the translation

What it counts on (the SPU's calling convention): at the root's return its frame and all below the stack pointer is
dead, and so are the volatile registers (2 to 79) but those of --out. Nothing here is particular to a module.
"""
import os, sys, struct, re, collections
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'ps3kit', 'tools'))
from spu_disasm import spu_decode

M32 = 0xFFFFFFFF
FLOAT = {'fa', 'fs', 'fm', 'fma', 'fms', 'fnms', 'fi', 'frest', 'frsqest', 'cuflt', 'csflt'}
STORES = {'stqd', 'stqx', 'stqa', 'stqr'}
LOADS = {'lqd', 'lqx', 'lqa', 'lqr'}
CGEN = {'cbd': 1, 'chd': 2, 'cwd': 4, 'cdd': 8, 'cbx': 1, 'chx': 2, 'cwx': 4, 'cdx': 8}
INDIRECT = -1        # what is no address in R.F: any call through a register (--ext reg); -ADDR: the one at ADDR (--icall, --idirect)
SELF = -(1 << 21)    # a call of the root to itself (--self); -(1 << 20) - ADDR: --step
NOPS = {'nop', 'lnop', 'hbr', 'hbra', 'hbrr'}
W0 = 0x000F          # bytes 0-3 as a bit mask, bit k = SPU byte k
ALL = 0xFFFF


class Ins:
    __slots__ = ('a', 'op', 'rt', 'src', 'imm', 'ch', 'tgt', 'raw', 'note', 'on')

    def __init__(s): s.a = s.op = s.rt = s.imm = s.ch = s.tgt = s.raw = s.note = s.on = None; s.src = []

    def __repr__(s):
        return '%05X %s rt=%s src=%s imm=%s' % (s.a, s.op, s.rt, s.src, s.imm)


def decode(ls, a):
    w = struct.unpack_from('>I', ls, a)[0]
    d = spu_decode(w, a); i = Ins(); i.a = a; i.op = d.mnemonic; i.raw = w
    ops = [x.strip() for x in d.operands.split(',')] if d.operands else []
    regs = [int(x[2:]) for x in ops if re.fullmatch(r'\$r\d+', x)]
    m = re.match(r'(-?0x[0-9A-Fa-f]+|-?\d+)\(\$r(\d+)\)$', ops[-1]) if ops else None
    op = i.op
    if op in NOPS:
        i.op = 'nop'; return i
    if op in ('sync', 'dsync', 'syncc'):
        i.op = 'fence'; return i
    if op in ('lqd', 'stqd'):
        i.imm = int(m.group(1), 0); i.src = [int(m.group(2))]
        if op == 'lqd': i.rt = regs[0]
        else: i.src.append(regs[0])
        return i
    if op in ('lqx', 'stqx'):
        i.src = regs[1:3]
        if op == 'lqx': i.rt = regs[0]
        else: i.src.append(regs[0])
        return i
    if op in ('lqa', 'lqr', 'stqa', 'stqr'):
        i.imm = int(ops[1], 0)
        if op[0] == 'l': i.rt = regs[0]
        else: i.src = [regs[0]]
        return i
    if op in ('br', 'bra'):
        i.op = 'br'; i.tgt = int(ops[-1], 0); return i
    if op in ('brsl', 'brasl'):
        i.op = 'brsl'; i.rt = regs[0]; i.tgt = int(ops[-1], 0); return i
    if op in ('brz', 'brnz', 'brhz', 'brhnz'):
        i.src = [regs[0]]; i.tgt = int(ops[-1], 0); return i
    if op == 'bi':
        i.src = [regs[-1]]; i.note = ('', 'e', 'd', '?')[w >> 18 & 3]
        return i
    if op in ('biz', 'binz', 'bihz', 'bihnz'):
        i.src = [regs[0], regs[1]]; i.note = ('', 'e', 'd', '?')[w >> 18 & 3]; return i
    if op == 'bisl':
        i.rt = regs[0]; i.src = [regs[1]]; i.note = ('', 'e', 'd', '?')[w >> 18 & 3]; return i
    if op == 'wrch':
        i.ch = ops[0]; i.src = [regs[0]]; return i
    if op in ('rdch', 'rchcnt'):
        i.ch = ops[1]; i.rt = regs[0]; return i
    if op == 'heqi':
        i.src = [regs[1]]; i.imm = int(ops[2], 0); return i
    if op in ('il', 'ila', 'ilhu', 'ilh', 'fsmbi'):
        i.rt = regs[0]; i.imm = int(ops[1], 0); return i
    if op == 'iohl':
        i.rt = regs[0]; i.src = [regs[0]]; i.imm = int(ops[1], 0); return i
    if op in ('frest', 'frsqest', 'fsm', 'fsmh', 'fsmb', 'orx', 'xsbh', 'xshw', 'xswd', 'gb', 'gbh', 'gbb', 'clz', 'cntb', 'fesd', 'frds'):
        i.rt = regs[0]; i.src = [regs[1]]; return i
    if op in ('addx', 'sfx', 'cgx', 'bgx', 'mpyhha', 'mpyhhau'):
        i.rt = regs[0]; i.src = [regs[1], regs[2], regs[0]]; return i
    if op in ('selb', 'shufb', 'fma', 'fms', 'fnms', 'mpya'):
        i.rt = regs[0]; i.src = regs[1:4]; return i
    if ops and not ops[-1].startswith('$'):
        i.rt = regs[0]; i.src = regs[1:]; i.imm = int(ops[-1], 0); return i
    if len(regs) == 3:
        i.rt = regs[0]; i.src = regs[1:]; return i
    raise SystemExit('decode: %s' % d)


# ---- SSA ----
class Val:
    __slots__ = ('id', 'reg', 'ins', 'blk', 'args', 'kind', 'lin', 'c16', 'dem', 'web', 'uses', 'fn', 'extra')

    def __init__(s, fn, kind, reg, ins=None, blk=None):
        s.id = len(fn.vals); fn.vals.append(s); s.fn = fn; s.kind = kind; s.reg = reg; s.ins = ins; s.blk = blk; s.args = []
        s.lin = None; s.c16 = None; s.dem = 0; s.web = None; s.uses = []; s.extra = None

    def __repr__(s):
        return 'v%d:r%s%s' % (s.id, s.reg, '=' + s.kind if s.kind != 'def' else '@%X' % s.ins.a)


class Func:
    def __init__(s, entry):
        s.entry = entry; s.vals = []; s.blocks = {}; s.order = []; s.calls = set(); s.mod = set(); s.ret_blocks = []; s.zero = []


class Region:
    def __init__(s, ls, root, jumps, consts):
        s.ls = ls; s.root = root; s.jumps = jumps; s.F = {}; s.consts = consts; s.used_consts = set(); s.ext = {}
        s.auto = {}; s.icall = {}                 # computed branches and calls: (function, address) -> targets (None: the return)
        s.tails = set(); s.tail = {}; s.guess = {}; s.hand = {}; s.steps = {}; s.lift = ''
        s.lqa = s.batch = s.lanes = False

    def const_pool(s, a):
        return s.consts[0] <= a < s.consts[1]


class Ext:
    """a function left to the lifted code: r3-r9 and the stack pointer in, all the volatile registers out. direct: called as
    the lifted code calls it"""
    def __init__(s, entry, args, direct=False):
        s.entry = entry; s.direct = direct; s.mod = {0} | set(range(2, 80)); s.uses_in = {1} | set(args); s.ein = {r: ALL for r in args}; s.ein[1] = ALL; s.xout = []


class Ind(Ext):
    """a call through the register at ADDR; fns: functions of the block it is known to go to"""
    def __init__(s, at, args, fns, direct):
        Ext.__init__(s, None, args, direct); s.at = at; s.fns = fns


class Step(Ext):
    """NAME(ctx, ls, in.., &out..) by hand at the head of the block at ADDR, every time it is entered"""
    def __init__(s, at, name, ins, outs):
        s.entry = None; s.at = at; s.name = name; s.fns = (); s.ins = ins; s.outs = outs; s.xout = []
        s.mod = {r for r, k in outs}; s.uses_in = {r for r, k in ins}; s.ein = {r: W0 if k == 's' else ALL for r, k in ins}


def build_cfg(R, entry):
    f = Func(entry); starts = {entry}; seen = {}; work = [entry]; succ = {}
    while work:
        a = work.pop()
        while a not in seen:
            i = decode(R.ls, a); seen[a] = i; nx = [a + 4]; op = i.op
            if op == 'br':
                nx = [i.tgt]
                if i.tgt == R.tail.get(a) or (i.tgt in R.tails and i.tgt != entry):
                    i.op = 'tail'; i.src = [0]; nx = []
                    if i.tgt not in R.ext: f.calls.add(i.tgt)
            elif op == 'brsl':
                j, k = decode(R.ls, i.tgt), decode(R.ls, i.tgt + 4)
                if j.op == 'ai' and j.rt == i.rt and j.imm == 8 and k.op == 'bi' and k.src == [i.rt] and k.note in ('d', 'e'):
                    i.op = 'intr'; i.note = k.note; nx = [a + 4 + 8]
                elif j.op == 'ai' and j.rt == i.rt and j.imm == 8 and k.op in ('biz', 'binz', 'bihz', 'bihnz') and k.src[-1] == i.rt and i.tgt == a + 4:
                    ed = k.raw >> 18 & 3
                    if ed not in (1, 2): raise SystemExit('a conditional branch that is no interrupt switch at %X' % a)
                    i.op = 'intrc'; i.note = k.op; i.on = int(ed == 1); i.src = [k.src[0]]; nx = [a + 4 + 8]
                elif i.rt == 126 or i.tgt == a + 4:
                    i.op = 'link'; i.imm = a + 4; nx = [i.tgt]; i.src = []
                else:
                    i.op = 'call'; i.src = []
                    if i.tgt == R.root and SELF in R.ext: i.tgt = SELF
                    if i.tgt not in R.ext: f.calls.add(i.tgt)
            elif op in ('brz', 'brnz', 'brhz', 'brhnz'): nx = [i.tgt, a + 4]
            elif op == 'bi':
                if -a in R.F: i.op = 'tail'; i.tgt = -a; i.src.append(0); nx = []; f.calls.update(R.F[-a].fns)
                elif a in R.jumps: i.op = 'switch'; nx = list(R.jumps[a])
                elif (entry, a) in R.auto: i.op = 'swret'; nx = [t for t in R.auto[entry, a] if t is not None]
                else: i.op = 'ret'; nx = []
            elif op in ('biz', 'binz', 'bihz', 'bihnz'):
                i.op = {'biz': 'retz', 'binz': 'retnz', 'bihz': 'rethz', 'bihnz': 'rethnz'}[op]; nx = [a + 4]
            elif op == 'bisl':
                if i.rt != 0 or i.note: raise SystemExit('bisl at %X: %s' % (a, 'an interrupt switch' if i.note else 'the link is not in r0'))
                if -a in R.F: i.op = 'call'; i.tgt = -a; f.calls.update(R.F[-a].fns)
                elif a in R.guess: i.op = 'call'; i.tgt = R.guess[a]; i.note = 'guess'; f.calls.add(i.tgt)
                elif INDIRECT in R.ext: i.op = 'call'; i.tgt = INDIRECT
                else:
                    # each target a block of its own (an address past the local store) with the call in it
                    i.op = 'icall'; nx = []
                    for k, t in enumerate(R.icall.get((entry, a), ())):
                        j = Ins(); j.a = a | (k + 1) << 20; j.op = 'call'; j.rt = 0; j.tgt = t; j.raw = i.raw
                        if t == a + 4: j.op = 'link'; j.imm = t     # straight on
                        q = Ins(); q.a = j.a + 4; q.op = 'br'; q.tgt = a + 4; q.raw = 0
                        seen[j.a] = j; succ[j.a] = [q.a]; seen[q.a] = q; succ[q.a] = [a + 4]; starts.add(j.a); starts.add(a + 4); nx.append(j.a); work.append(a + 4)
                        if t not in R.ext and t != a + 4: f.calls.add(t)
            elif op in ('stop', 'stopd', 'iret', 'bisled'): raise SystemExit('%s at %X' % (op, a))
            succ[a] = nx
            if nx != [a + 4]:
                for t in nx: starts.add(t)
                if i.op in ('retz', 'retnz', 'rethz', 'rethnz'): starts.add(a + 4)
                work += nx; break
            a += 4
    # joins: an address reached from two places
    pred = collections.Counter(t for a in succ for t in succ[a])
    for a in succ:
        for t in succ[a]:
            if t != a + 4 or pred[t] > 1: starts.add(t)
    for a in seen:
        if a - 4 in succ and a not in succ[a - 4] and pred[a]: starts.add(a)
    for b in sorted(starts):
        if b not in seen: continue
        ins = []; a = b
        if b in R.steps: i = Ins(); i.a = b; i.op = 'call'; i.raw = 0; i.tgt = R.steps[b]; ins.append(i)
        while True:
            ins.append(seen[a]); nx = succ[a]
            if nx != [a + 4] or (a + 4) in starts: break
            a += 4
        f.blocks[b] = dict(a=b, ins=ins, succ=list(dict.fromkeys(succ[a])), pred=[])
    for b in f.blocks.values():
        for t in b['succ']: f.blocks[t]['pred'].append(b['a'])
    # reverse post-order
    vis = set(); post = []
    st = [(entry, iter(f.blocks[entry]['succ']))]; vis.add(entry)
    while st:
        n, it = st[-1]
        for t in it:
            if t not in vis: vis.add(t); st.append((t, iter(f.blocks[t]['succ']))); break
        else: post.append(n); st.pop()
    f.order = post[::-1]
    return f


def reads(i):
    return list(i.src)


def build_ssa(R, f):
    regs = set()
    for b in f.blocks.values():
        for i in b['ins']:
            regs.update(i.src)
            if i.rt is not None: regs.add(i.rt)
            if i.op in ('call', 'tail'): regs.update(R.F[i.tgt].mod); regs.update(R.F[i.tgt].uses_in)
            if i.note == 'guess': regs.update(R.F[INDIRECT].uses_in)
    regs |= {0, 1}
    f.regs = sorted(regs); f.entryv = {r: Val(f, 'entry', r) for r in f.regs}
    phi = {}
    for b in f.order:
        if b == f.entry and not f.blocks[b]['pred']: phi[b] = dict(f.entryv)
        elif len(f.blocks[b]['pred']) == 1 and b != f.entry: phi[b] = None
        else: phi[b] = {r: Val(f, 'phi', r, blk=b) for r in f.regs}
    out = {}
    for b in f.order:   # RPO: a single predecessor is done before (it dominates)
        cur = dict(phi[b]) if phi[b] is not None else dict(out[f.blocks[b]['pred'][0]])
        B = f.blocks[b]; B['in'] = dict(cur); B['v'] = []
        for i in B['ins']:
            rec = dict(i=i, use=[cur[r] for r in i.src], d=None)
            if i.op in ('call', 'tail'):
                g = R.F[i.tgt]; rec['cin'] = {r: cur[r] for r in set(g.uses_in) | (R.F[INDIRECT].uses_in if i.note == 'guess' else set()) if r in cur}; rec['cout'] = {}
                for r in sorted(g.mod):
                    if r == 0 and i.op == 'tail': continue      # (it returns to this one's caller)
                    v = Val(f, 'callout', r, i, b); rec['cout'][r] = v; cur[r] = v
                if i.op == 'tail': rec['rv'] = dict(cur)
            elif i.op in ('ret', 'retz', 'retnz', 'rethz', 'rethnz') or (i.op == 'swret' and None in R.auto[f.entry, i.a]):
                rec['rv'] = dict(cur)
            elif i.rt is not None and i.op not in ('intr', 'intrc', 'icall'):
                v = Val(f, 'def', i.rt, i, b); v.args = rec['use']; rec['d'] = v; cur[i.rt] = v
            B['v'].append(rec)
        out[b] = cur
    for b in f.order:
        if phi[b] is None: continue
        for r, v in phi[b].items():
            if v.kind == 'phi':
                v.args = [out[p][r] for p in f.blocks[b]['pred']] + ([f.entryv[r]] if b == f.entry else [])
    # trivial phis
    # (optimistic, so that phis that only feed each other round an irreducible loop go too)
    val = {}; phis = [v for v in f.vals if v.kind == 'phi']; own = set()

    def find(v): return val.get(v) if v.kind == 'phi' else v
    ch = True
    while ch:
        ch = False
        for v in phis:
            if v in own: continue
            s = {find(x) for x in v.args} - {None}
            if len(s) > 1: own.add(v); val[v] = v; ch = True
            elif s:
                x = s.pop()
                if val.get(v) is not x: val[v] = x; ch = True
    f.find = find
    for v in f.vals: v.args = [find(x) for x in v.args]
    for b in f.order:
        B = f.blocks[b]; B['in'] = {r: find(v) for r, v in B['in'].items()}
        for rec in B['v']:
            rec['use'] = [find(x) for x in rec['use']]
            for k in ('cin', 'rv'):
                if k in rec: rec[k] = {r: find(x) for r, x in rec[k].items()}


# ---- constants and addresses ----
def splat(w): return struct.pack('>I', w & M32) * 4
def words(c): return list(struct.unpack('>4I', c))
def halves(c): return list(struct.unpack('>8H', c))


def const_eval(R, v):
    i = v.ins; op = i.op
    if op == 'il' or op == 'ila': return splat(i.imm)
    if op == 'ilhu': return splat(i.imm << 16)
    if op == 'ilh': return struct.pack('>H', i.imm & 0xFFFF) * 8
    if op == 'fsmbi': return bytes(0xFF if i.imm >> (15 - k) & 1 else 0 for k in range(16))
    if op == 'link': return struct.pack('>4I', i.imm, 0, 0, 0)
    if (op == 'lqr' or (op == 'lqa' and R.lqa)) and R.const_pool(i.imm & 0x3FFF0): R.used_consts.add(i.imm & 0x3FFF0); return bytes(R.ls[i.imm & 0x3FFF0:(i.imm & 0x3FFF0) + 16])
    if not v.args: return None
    if R.batch and op in CGEN: return mask_const(v)     # so that what is made of an insertion mask is known as well
    a = [x.c16 for x in v.args]
    if any(x is None for x in a):
        return None
    w = [words(x) for x in a]
    if op == 'iohl': return struct.pack('>4I', *[x | i.imm & 0xFFFF for x in w[0]])
    if op == 'ai': return struct.pack('>4I', *[(x + i.imm) & M32 for x in w[0]])
    if op == 'a': return struct.pack('>4I', *[(x + y) & M32 for x, y in zip(w[0], w[1])])
    if op == 'sf': return struct.pack('>4I', *[(y - x) & M32 for x, y in zip(w[0], w[1])])
    if op == 'sfi': return struct.pack('>4I', *[(i.imm - x) & M32 for x in w[0]])
    if op == 'ori': return struct.pack('>4I', *[(x | i.imm) & M32 for x in w[0]])
    if op == 'andi': return struct.pack('>4I', *[(x & i.imm) & M32 for x in w[0]])
    if op == 'and': return bytes(x & y for x, y in zip(*a))
    if op == 'or': return bytes(x | y for x, y in zip(*a))
    if op == 'nor': return bytes(~(x | y) & 255 for x, y in zip(*a))
    if op == 'andbi': return bytes(x & i.imm & 255 for x in a[0])
    if op == 'shli': return struct.pack('>4I', *[(x << (i.imm & 63)) & M32 if (i.imm & 63) < 32 else 0 for x in w[0]])
    if op == 'shlqbyi': n = i.imm & 31; return (a[0] + bytes(32))[n:n + 16]
    if op == 'rotqbyi': n = i.imm & 15; return (a[0] * 2)[n:n + 16]
    if R.lqa:
        if op == 'orbi': return bytes(x | i.imm & 255 for x in a[0])
        if op == 'xorbi': return bytes(x ^ i.imm & 255 for x in a[0])
        if op == 'ilh': return struct.pack('>H', i.imm & 0xFFFF) * 8
    return None


def lin_add(x, y, k=1):
    d = dict(x)
    for r, c in y.items():
        d[r] = (d.get(r, 0) + k * c) & M32
        if d[r] == 0 and r is not None: del d[r]
    return d


def lin_of(v):
    """the preferred word as sum(coef * root value) + constant (key None)"""
    i = v.ins; op = i.op; a = v.args
    if v.c16 is not None: return {None: words(v.c16)[0]}
    if op in ('ai', 'ahi') and op == 'ai': return lin_add(a[0].lin, {None: i.imm & M32})
    if op == 'a': return lin_add(a[0].lin, a[1].lin)
    if op == 'sf': return lin_add(a[1].lin, a[0].lin, -1)
    if op == 'sfi': return lin_add({None: i.imm & M32}, a[0].lin, -1)
    if op == 'ori' and i.imm == 0: return a[0].lin
    if op in ('shlqbyi', 'rotqbyi') and i.imm & 31 == 0: return a[0].lin
    if op == 'shli' and (i.imm & 63) < 32: return {r: (c << i.imm) & M32 for r, c in a[0].lin.items() if (c << i.imm) & M32 or r is None}
    if op == 'or' or op == 'and':
        if a[0] is a[1]: return a[0].lin
    return {v: 1, None: 0}


def lin_const(l):
    return l.get(None, 0) if all(r is None for r in l) else None


def aligned_root(r):
    return r.kind == 'entry' and r.reg == 1     # the stack pointer: a multiple of 16


def mod16(l):
    """the value mod 16 if known"""
    for r, c in l.items():
        if r is not None and c & 15 and not aligned_root(r): return None
    return l.get(None, 0) & 15


def lin_sub(x, y): return lin_add(x, y, -1)
def lin_key(l): return tuple(sorted((r.id, c) for r, c in l.items() if r is not None)) + ((-1, l.get(None, 0)),)


def forms(R, f):
    for v in f.vals:
        v.uses = []
    for v in f.vals:
        if v.kind != 'def': v.lin = {v: 1, None: 0}
    for b in f.order:
        for rec in f.blocks[b]['v']:
            v = rec['d']
            if v is None: continue
            for x in v.args:
                if x.lin is None: x.lin = {x: 1, None: 0}
            v.c16 = const_eval(R, v); v.lin = lin_of(v)


def ea(rec):
    i = rec['i']; op = i.op; u = rec['use']
    if op in ('lqd', 'stqd'): return lin_add(u[0].lin, {None: i.imm & M32})
    if op in ('lqx', 'stqx'): return lin_add(u[0].lin, u[1].lin)
    return {None: i.imm & 0x3FFFF}


def saves(R, f):
    """the frame's saves of the caller's registers; which registers come back unchanged"""
    sp0 = f.entryv[1]; st = collections.defaultdict(list)
    for b in f.order:
        for rec in f.blocks[b]['v']:
            if rec['i'].op in STORES:
                l = ea(rec)
                if set(l) <= {sp0, None} and l.get(sp0) == 1: st[l.get(None, 0)].append(rec)
    slot = {}
    for k, rs in st.items():
        v = rs[0]['use'][-1]
        if len(rs) == 1 and v.kind == 'entry' and (v.reg <= 1 or v.reg >= 80): slot[k] = v; rs[0]['save'] = v
    f.slot = slot
    kept = None
    for b in f.order:
        for rec in f.blocks[b]['v']:
            if 'rv' not in rec: continue
            k = set()
            for r, v in rec['rv'].items():
                e = f.entryv[r]
                if v is e: k.add(r); continue
                if v.lin == {e: 1, None: 0} or (v.lin.get(e) == 1 and len(v.lin) == 2 and v.lin[None] == 0): k.add(r); continue
                if v.kind == 'def' and v.ins.op in LOADS:
                    rr = next(q for q in f.blocks[v.blk]['v'] if q['d'] is v); l = ea(rr)
                    if set(l) <= {sp0, None} and l.get(sp0) == 1 and slot.get(l.get(None, 0)) is e: k.add(r)
            i = rec['i']; lr = rec['use'][-1]
            if i.op == 'swret':     # resolve() has looked
                kept = k if kept is None else kept & k; continue
            if lr is not f.entryv[0] and lr.lin != {f.entryv[0]: 1, None: 0}:
                rr = next((q for b2 in f.order for q in f.blocks[b2]['v'] if q['d'] is lr), None)
                l = ea(rr) if rr is not None and lr.ins.op in LOADS else {}
                if not (set(l) <= {sp0, None} and l.get(sp0) == 1 and slot.get(l.get(None, 0)) is f.entryv[0]): raise SystemExit('not a return: %X' % i.a)
            kept = k if kept is None else kept & k
            rec['lr'] = lr
            if 0 not in k and not (lr.kind == 'entry' and lr.reg == 0) and lr.lin != {f.entryv[0]: 1, None: 0}: raise SystemExit('return address at %X' % i.a)
    f.mod = set(f.regs) - (kept or set())
    f.kept = kept or set()


# ---- computed branches ----
MASKS = {'ceq', 'ceqi', 'cgt', 'cgti', 'clgt', 'clgti', 'fcgt', 'fceq', 'fcmgt', 'fsm'}


def is_mask(v, seen=()):
    """each word is 0 or all ones"""
    if v.c16 is not None: return all(w in (0, M32) for w in words(v.c16))
    if v in seen: return True
    if v.kind == 'phi': return all(is_mask(x, seen + (v,)) for x in v.args)
    if v.kind != 'def': return False
    op = v.ins.op
    if op in MASKS: return True
    if op in ('and', 'or', 'nor', 'xor', 'andc', 'orc', 'selb', 'nand'): return all(is_mask(x, seen + (v,)) for x in v.args)
    if op in ('shlqbyi', 'rotqbyi') and (v.ins.imm & 3) == 0 or op == 'ori' and v.ins.imm == 0: return is_mask(v.args[0], seen + (v,))
    if op == 'xshw': return v.args[0].kind == 'def' and v.args[0].ins.op in ('ceqh', 'ceqhi', 'cgth', 'cgthi', 'clgth', 'clgthi')
    return False


def targets(R, f, slot, v, at, seen):
    """the addresses v can hold: of the code, or None for the return address"""
    e0 = f.entryv[0]
    if v in seen: return set()
    seen.add(v)
    if v.c16 is not None: return {words(v.c16)[0] & 0x3FFFF}
    if v is e0 or v.lin == {e0: 1, None: 0}: return {None}
    if v.kind == 'phi': return set().union(*[targets(R, f, slot, x, at, seen) for x in v.args])
    if v.kind == 'def':
        op = v.ins.op
        if op in ('ai', 'ori', 'rotqbyi', 'shlqbyi') and (v.ins.imm & 31) == 0 and (op != 'ai' or v.ins.imm == 0): return targets(R, f, slot, v.args[0], at, seen)
        if op == 'selb' and is_mask(v.args[2]): return targets(R, f, slot, v.args[0], at, seen) | targets(R, f, slot, v.args[1], at, seen)
        if op in LOADS:
            rr = next(q for q in f.blocks[v.blk]['v'] if q['d'] is v); l = ea(rr); sp0 = f.entryv[1]
            if set(l) <= {sp0, None} and l.get(sp0) == 1 and slot.get(l.get(None, 0)) is e0: return {None}
        if op == 'rotqby' and R.lqa and v.args[0].c16 is not None: return {x & 0x3FFFF for x in words(v.args[0].c16)}   # a row of a table
    raise SystemExit('the target of %X: %s %s' % (at, v, v.ins if v.kind == 'def' else ''))


def resolve(R, f):
    """R.auto and R.icall from what the registers can hold; True if something is new (the graph has to be built again)"""
    slot = {}; sp0 = f.entryv[1]; st = collections.defaultdict(list); new = False
    for b in f.order:
        for rec in f.blocks[b]['v']:
            if rec['i'].op in STORES:
                l = ea(rec)
                if set(l) <= {sp0, None} and l.get(sp0) == 1: st[l.get(None, 0)].append(rec)
    for k, rs in st.items():
        if len(rs) == 1: slot[k] = rs[0]['use'][-1]
    for b in f.order:
        for rec in f.blocks[b]['v']:
            i = rec['i']
            if i.op in ('ret', 'swret'):
                t = targets(R, f, slot, rec['use'][-1], i.a, set())
                if t == {None} and i.op == 'ret': continue
                t = sorted(t, key=lambda x: -1 if x is None else x)
                if R.auto.get((f.entry, i.a)) != t: R.auto[f.entry, i.a] = t; new = True
            elif i.op == 'icall':
                t = sorted(targets(R, f, slot, rec['use'][0], i.a, set()))
                if R.icall.get((f.entry, i.a)) != t: R.icall[f.entry, i.a] = t; new = True
    return new


def quick(rec):
    """a computed branch on a selb of its own block between two addresses: (selb value, address if the mask is 0, if not)"""
    v = rec['use'][-1]
    if v.kind != 'def' or v.ins.op != 'selb' or v.c16 is not None: return None
    e0 = v.fn.entryv[0]; r = [v]
    for x in v.args[:2]:
        if x is e0 or x.lin == {e0: 1, None: 0}: r.append(None)
        elif x.c16 is not None: r.append(words(x.c16)[0] & 0x3FFFF)
        else: return None
    return r


# ---- which bytes are read ----
def wcl(d):   # to whole words
    r = 0
    for w in range(4):
        if d >> (4 * w) & 15: r |= 15 << (4 * w)
    return r


def lowcl(d):   # each word: from its first byte read to its last (a carry comes from below)
    r = 0
    for w in range(4):
        n = d >> (4 * w) & 15
        if n:
            k = 0
            while not n >> k & 1: k += 1
            r |= (15 & ~((1 << k) - 1)) << (4 * w)
    return r


def hcl(d):
    r = 0
    for h in range(8):
        if d >> (2 * h) & 3: r |= 3 << (2 * h)
    return r


def cbytes(c): return [c[k] for k in range(16)]


def shuf_map(m):
    """a constant shufb mask: for each result byte (source 0/1, byte) or a constant"""
    r = []
    for c in m:
        if c & 0xC0 == 0x80: r.append(('k', 0))
        elif c & 0xE0 == 0xC0: r.append(('k', 0xFF))
        elif c & 0xE0 == 0xE0: r.append(('k', 0x80))
        else: r.append((c >> 4 & 1, c & 15))
    return r


def cgen_mask(size, pos):
    m = list(range(16, 32)); pos &= 16 - size
    b = {1: [3], 2: [2, 3], 4: [0, 1, 2, 3], 8: list(range(8))}[size]
    for k in range(size): m[pos + k] = b[k]
    return bytes(m)


def cgen_pos(v):
    """the insert position's linear form of a cXd / cXx value"""
    i = v.ins
    return lin_add(v.args[0].lin, {None: i.imm & M32}) if i.imm is not None else lin_add(v.args[0].lin, v.args[1].lin)


def mask_const(v):
    if v.c16 is not None: return v.c16
    if v.kind == 'def' and v.ins.op in CGEN:
        p = mod16(cgen_pos(v))
        if p is not None: return cgen_mask(CGEN[v.ins.op], p)
    return None


def rot_const(R, v):
    """rotqby/shlqby with a count known mod 16 against the quadword's own address: (load rec, c) with byte k = Q[(A + c + k) & 15]"""
    q = v.args[0]
    if q.kind != 'def' or q.ins.op not in LOADS: return None
    d = lin_sub(v.args[1].lin, q.extra['ea']); c = mod16(d)
    if any(r is not None and aligned_root(r) and cc & 15 for r, cc in d.items()): pass
    return c


def src_dem(R, v, d):
    """bytes read of each argument for the result bytes d"""
    i = v.ins; op = i.op; a = v.args; n = len(a)
    if op in ('a', 'sf', 'ai', 'sfi'): return [lowcl(d)] * n
    if op in ('ori', 'andi', 'xori'):
        im = struct.pack('>I', i.imm & M32) * 4
        return [sum(1 << k for k in range(16) if d >> k & 1 and not (op == 'andi' and im[k] == 0) and not (op == 'ori' and im[k] == 255))]
    if op in ('and', 'or', 'nor', 'andc'):
        r = [d, d]
        for x in (0, 1):
            c = a[1 - x].c16
            if c is None: continue
            kill = {'and': 0, 'or': 255, 'nor': 255, 'andc': 255 if x == 0 else 0}[op]
            r[x] = sum(1 << k for k in range(16) if d >> k & 1 and c[k] != kill)
        return r
    if op in ('xor', 'orc', 'eqv', 'nand'): return [d, d]
    if op in ('ceqbi', 'cgtbi', 'clgtbi', 'andbi', 'orbi', 'xorbi', 'ceqb', 'cgtb', 'clgtb', 'cntb', 'avgb', 'absdb'): return [d] * n
    if op == 'selb':
        c = a[2].c16
        if c is not None: return [sum(1 << k for k in range(16) if d >> k & 1 and c[k] != 255), sum(1 << k for k in range(16) if d >> k & 1 and c[k] != 0), 0]
        return [d, d, d]
    if op in ('ceqhi', 'cgthi', 'clgthi', 'ahi', 'sfhi', 'shlhi', 'rothmi', 'ah', 'sfh', 'clgth', 'cgth', 'ceqh', 'andhi', 'rotmahi', 'rothi', 'orhi', 'xorhi'): return [hcl(d)] * n
    if op in ('shlh', 'roth', 'rothm', 'rotmah'): return [hcl(d), hcl(d) & 0xAAAA]
    if op == 'xsbh': return [sum(2 << (2 * h) for h in range(8) if d >> (2 * h) & 3)]
    if op == 'xshw': return [sum(12 << (4 * w) for w in range(4) if d >> (4 * w) & 15)]
    if op == 'xswd': return [(0xF0 if d & 0xFF else 0) | (0xF000 if d >> 8 else 0)]
    if op in ('fsm',): return [8] if d else [0]
    if op in ('fsmb', 'fsmh'): return [12] if d else [0]
    if op == 'orx': return [ALL if d & 15 else 0]
    if op == 'gb': return [0x8888 if d & 8 else 0]      # (the rest of the result is 0)
    if op == 'gbh': return [0xAAAA if d & 8 else 0]
    if op == 'gbb': return [(0xFF00 if d & 8 else 0) | (0xFF if d & 4 else 0)]
    if op in ('mpyu', 'mpyui', 'mpy', 'mpyi', 'mpys'): return [sum(12 << (4 * w) for w in range(4) if d >> (4 * w) & 15)] * n
    if op == 'mpya': return [sum(12 << (4 * w) for w in range(4) if d >> (4 * w) & 15)] * 2 + [lowcl(d)]
    if op == 'mpyh': return [sum(3 << (4 * w) for w in range(4) if d >> (4 * w) & 15), sum(12 << (4 * w) for w in range(4) if d >> (4 * w) & 15)]
    if op in ('mpyhhu', 'mpyhh'): return [sum(3 << (4 * w) for w in range(4) if d >> (4 * w) & 15)] * 2
    if op in ('mpyhhau', 'mpyhha'): return [sum(3 << (4 * w) for w in range(4) if d >> (4 * w) & 15)] * 2 + [lowcl(d)]
    if op in ('shl', 'rotm', 'rotma', 'rot'):
        return [wcl(d), sum(8 << (4 * w) for w in range(4) if d >> (4 * w) & 15)]
    if op in ('shli', 'rotmi', 'rotmai', 'roti', 'ceq', 'ceqi', 'cgt', 'cgti', 'clgt', 'clgti', 'cg', 'bg', 'fa', 'fs', 'fm', 'fi',
              'fma', 'fms', 'fnms', 'fcgt', 'fceq', 'fcmgt', 'clz', 'frest', 'frsqest', 'cuflt', 'csflt', 'cfltu', 'cflts'): return [wcl(d)] * n
    if op in ('addx', 'sfx', 'cgx', 'bgx'):
        r = lowcl(d) if op in ('addx', 'sfx') else wcl(d); return [r, r, sum(8 << (4 * w) for w in range(4) if d >> (4 * w) & 15)]
    if op == 'sumb': return [sum(m << (4 * w) for w in range(4) if d >> (4 * w) & m2) for m, m2 in ((15, 12), (15, 3))]
    if op == 'iohl': return [d]
    if op in ('rotqbyi', 'shlqbyi', 'rotqmbyi'):
        s = 0
        for k in range(16):
            if not d >> k & 1: continue
            if op == 'rotqbyi': s |= 1 << ((k + i.imm) & 15)
            elif op == 'shlqbyi': n2 = i.imm & 31; s |= 1 << (k + n2) if k + n2 < 16 else 0
            else: n2 = -i.imm & 31; s |= 1 << (k - n2) if k >= n2 else 0
        return [s]
    if op == 'rotqby':
        c = lin_const(a[1].lin)
        if c is None and a[1].c16 is None:
            q = mod16(a[1].lin); c = q
        if c is not None: return [sum(1 << ((k + c) & 15) for k in range(16) if d >> k & 1), 0]
        return [ALL if d else 0, 8 if d else 0]
    if op in ('rotqmby', 'shlqby', 'shlqbi', 'rotqbi', 'rotqmbi', 'shlqbybi', 'rotqbybi', 'rotqmbybi'): return [ALL if d else 0, 8 if d else 0]
    if op in ('shlqbii', 'rotqmbii', 'rotqbii'): return [ALL if d else 0]
    if op == 'shufb':
        m = mask_const(a[2])
        if m is None:
            if a[2].kind == 'def' and a[2].ins.op in CGEN:
                sz = CGEN[a[2].ins.op]; return [{1: 8, 2: 12, 4: 15, 8: 255}[sz], ALL, ALL] if d else [0, 0, 0]
            return [ALL, ALL, ALL] if d else [0, 0, 0]
        r = [0, 0, 0]
        for k, (s, x) in enumerate(shuf_map(m)):
            if d >> k & 1 and s != 'k': r[s] |= 1 << x
        return r
    if op in LOADS: return [W0 if d else 0] * n
    if op in CGEN: return [W0 if d else 0] * n     # (the low four bits)
    if op in ('rdch', 'rchcnt', 'il', 'ila', 'ilhu', 'ilh', 'fsmbi', 'link'): return []
    raise SystemExit('demand: %s' % op)


def partial_stores(R, f):
    """for each store: the elements it inserts into what is there, if that is all it does"""
    for b in f.order:
        mem = {}   # key of the address -> (value, address form, stores of unknown relation since)
        for rec in f.blocks[b]['v']:
            i = rec['i']
            if i.op in ('call', 'tail', 'intr', 'intrc') or (i.op == 'wrch' and i.ch == 'MFC_Cmd') or i.op == 'fence':
                mem = {}; continue
            if i.op in LOADS:
                l = ea(rec); rec['d'].extra = dict(ea=l, rec=rec)
                mem[lin_key(l)] = (rec['d'], l, [])
            elif i.op in STORES:
                l = ea(rec); key = lin_key(l); x = rec['use'][-1]; rec['ea'] = l
                have = mem.get(key); pieces = []; y = x; ok = False
                while have is not None:
                    if y is have[0]: ok = True; break
                    if y.kind == 'def' and y.ins.op == 'shufb' and y.args[2].kind == 'def' and y.args[2].ins.op in CGEN and y.blk == b:
                        pieces.append(y); y = y.args[1]
                    else: break
                if ok and pieces: rec['pieces'] = pieces[::-1]; rec['unk'] = list(have[2])
                new = {}
                for k, (vv, ll, u) in mem.items():
                    if k == key: continue
                    d = lin_sub(l, ll); c = lin_const(d)
                    if c is None: new[k] = (vv, ll, u + [rec])
                    elif c & 15 == 0: new[k] = (vv, ll, u)
                    elif mod16(l) is not None and mod16(ll) is not None and (l.get(None, 0) & ~15) != (ll.get(None, 0) & ~15): new[k] = (vv, ll, u)
                new[key] = (x, l, []); mem = new


def through(rec):
    """a call or tail call through a register, its first"""
    return len(rec['use']) > (rec['i'].op == 'tail')


def demands(R, f, Xg):
    """fixpoint over f's values; returns whether anything grew"""
    grew = False; work = []

    def need(v, d):
        nonlocal grew
        if v.c16 is not None and not (v.kind == 'def' and v.ins.op == 'lqr' and False): return
        if d & ~v.dem: v.dem |= d; grew = True; work.append(v)
    for b in f.order:
        if b in R.hand:
            for r, k in R.hand[b]['in']: need(f.blocks[b]['in'][r], W0 if k == 's' else ALL)
            for r, k in R.hand[b]['out']:
                x = f.blocks[b]['in'][r]
                if x.kind == 'phi' and x.blk == b: need(x, W0 if k == 's' else ALL)
        for rec in f.blocks[b]['v']:
            i = rec['i']; op = i.op; u = rec['use']
            if op in STORES:
                if rec.get('save') is not None and not (f.root and rec['save'].reg == 0): continue
                for x in u[:-1]: need(x, W0)
                if 'pieces' in rec:
                    for s in rec['pieces']:
                        m = s.args[2]; need(s.args[0], {1: 8, 2: 12, 4: 15, 8: 255}[CGEN[m.ins.op]])
                        if mod16(cgen_pos(m)) is None:
                            for x in m.args: need(x, W0)
                else: need(u[-1], ALL)
            elif op in ('brz', 'brnz', 'heqi', 'wrch', 'switch', 'retz', 'retnz', 'icall'): need(u[0], W0)
            elif op == 'swret':
                q = quick(rec); need(q[0].args[2] if q else u[-1], W0)
            elif op in ('brhz', 'brhnz', 'rethz', 'rethnz'): need(u[0], 12)
            elif op in ('call', 'tail'):
                if through(rec): need(u[0], W0)
                for r, d in R.F[i.tgt].ein.items(): need(rec['cin'][r], d)
                if i.note == 'guess':
                    for r, d in R.F[INDIRECT].ein.items(): need(rec['cin'][r], d)
            elif op == 'intrc': need(u[0], 12 if 'h' in i.note else W0)
            if 'rv' in rec:
                for r, d in Xg.items():
                    if r in f.mod or f.root: need(rec['rv'][r], d)
    for v in f.vals:
        if v.dem: work.append(v)
    while work:
        v = work.pop()
        if v.kind == 'phi':
            for x in v.args: need(x, v.dem)
        elif v.kind == 'def' and v.c16 is None:
            for x, d in zip(v.args, src_dem(R, v, v.dem)):
                if d: need(x, d)
    return grew


# ---- C ----
def cw(x): return '0x%Xu' % (x & M32)
def cvec(c):
    w = words(c)
    if c == bytes(16): return '_mm_setzero_si128()'
    if len(set(w)) == 1: return '_mm_set1_epi32((int)%s)' % cw(w[0])
    return '_mm_setr_epi32(%s)' % ', '.join('(int)' + cw(x) for x in w)


class Emit:
    def __init__(s, R, f, prefix):
        s.R = R; s.f = f; s.P = prefix; s.out = []; s.decl = {}; s.tmp = {}

    def webs(s):
        par = {}

        def find(v):
            while par.get(v, v) is not v: v = par[v]
            return v
        for v in s.f.vals:
            if v.kind == 'phi' and v.dem:
                for x in v.args:
                    if x.c16 is not None: continue
                    a, b = find(v), find(x)
                    if a is not b: par[a] = b
        grp = collections.defaultdict(list)
        for v in s.f.vals:
            if v.dem: grp[find(v)].append(v)
        n = collections.Counter()
        for root in sorted(grp, key=lambda v: (v.reg, v.id)):
            g = grp[root]; d = 0; fl = False
            for v in g:
                d |= v.dem
                if v.kind == 'def' and v.ins.op in FLOAT: fl = True
            k = 'V' if d & ~W0 or fl else 'S'
            r = root.reg; name = 'r%d' % r + ('_%d' % n[r] if n[r] else ''); n[r] += 1
            for v in g: v.web = (name, k)
            s.decl[name] = k
        # a constant into a phi: assigned at the end of its predecessor... (its own definition point)
        for v in s.f.vals:
            if v.kind == 'phi' and v.dem:
                for x in v.args:
                    if x.c16 is not None:
                        if x.extra is None or not isinstance(x.extra, dict): x.extra = {}
                        x.extra.setdefault('into', set()).add(v.web)

    # values in expressions
    def S(s, v, d=W0):
        if v.c16 is not None: return cw(words(v.c16)[0])
        if v.web is None: return '0u /* not read */'
        return v.web[0] if v.web[1] == 'S' else 'spu_xw(%s)' % v.web[0]

    def V(s, v):
        if v.c16 is not None: return cvec(v.c16)
        if v.web is None: return '_mm_setzero_si128()'
        return v.web[0] if v.web[1] == 'V' else '_mm_cvtsi32_si128((int)%s)' % v.web[0]

    def U(s, v): return 'spu_xu(%s)' % s.V(v)

    def lc(s, l, rec):
        """the address of a load or store"""
        i = rec['i']; u = rec['use']
        c = lin_const(l)
        if c is not None: return cw(c & 0x3FFFF)
        if i.op in ('lqd', 'stqd'): return '%s + %s' % (s.S(u[0]), cw(i.imm)) if i.imm else s.S(u[0])
        return '%s + %s' % (s.S(u[0]), s.S(u[1]))

    def temp(s, key, ty):
        if key not in s.tmp: s.tmp[key] = ('t%d' % len(s.tmp), ty)
        return s.tmp[key][0]

    def extracts(s):
        """which loads are read by scalars only, and which scalars"""
        users = collections.defaultdict(list)
        for v in s.f.vals:
            if not v.dem or v.c16 is not None: continue
            if v.kind == 'phi':
                for x in v.args: users[x].append(('phi', v, None))
            elif v.kind == 'def':
                for n, (x, d) in enumerate(zip(v.args, src_dem(s.R, v, v.dem))):
                    if d: users[x].append(('arg', v, n))
        for b in s.f.order:
            if b in s.R.hand:
                for r, k in s.R.hand[b]['in']: users[s.f.blocks[b]['in'][r]].append(('w' if k == 's' else 'v', s.f.blocks[b]['v'][0], None))
            for rec in s.f.blocks[b]['v']:
                i = rec['i']; u = rec['use']; op = i.op
                if op in STORES:
                    if rec.get('save') is not None and not (s.f.root and rec['save'].reg == 0): continue
                    for x in u[:-1]: users[x].append(('w', rec, None))
                    if 'pieces' in rec:
                        for p in rec['pieces']:
                            sz = CGEN[p.args[2].ins.op]; users[p.args[0]].append(('w' if sz < 8 else 'v', rec, None))
                            for x in p.args[2].args: users[x].append(('w', rec, None))
                    else: users[u[-1]].append(('v', rec, None))
                elif op in ('brz', 'brnz', 'heqi', 'wrch', 'switch', 'retz', 'retnz', 'brhz', 'brhnz', 'rethz', 'rethnz', 'icall'): users[u[0]].append(('w', rec, None))
                elif op == 'swret': q = quick(rec); users[q[0].args[2] if q else u[-1]].append(('w', rec, None))
                elif op in ('call', 'tail'):
                    if through(rec): users[u[0]].append(('w', rec, None))
                    for r, d in s.R.F[i.tgt].ein.items(): users[rec['cin'][r]].append(('w' if not d & ~W0 else 'v', rec, None))
                    if i.note == 'guess':
                        for r in s.R.F[INDIRECT].ein: users[rec['cin'][r]].append(('v', rec, None))
                elif op == 'intrc': users[u[0]].append(('w', rec, None))
                if 'rv' in rec:
                    for r, d in rec['rv'].items():
                        if r in s.f.xout: users[d].append(('v', rec, None))
        s.users = users
        for v in s.f.vals:
            if v.kind != 'def' or v.ins.op not in LOADS or not v.dem or v.c16 is not None: continue
            ex = {}; vec = False
            for how, w, n in users[v]:
                if how == 'arg':
                    op = w.ins.op
                    if n == 0 and w.dem and not (w.dem & ~W0) and op in ('rotqbyi', 'shlqbyi', 'rotqby') and not (op == 'shlqbyi' and (w.ins.imm & 31) > 12):
                        if op == 'rotqby':
                            c = rot_const(s.R, w); cc = lin_const(w.args[1].lin)
                            if cc is not None: ex[w] = ('q', cc & 15); continue
                            if c is None:
                                mm = mod16(w.args[1].lin)
                                if mm is not None: ex[w] = ('q', mm); continue
                                vec = True; continue
                            ex[w] = ('a', c)
                        else: ex[w] = ('q', w.ins.imm & 15)
                        continue
                    if v.web[1] == 'S': continue
                    vec = True
                elif how == 'w':
                    if v.web[1] != 'S': vec = True
                else:
                    vec = True
            v.extra['ex'] = ex; v.extra['vec'] = vec or (v.web[1] == 'S' and any(not (h == 'arg' and w in ex) for h, w, n in users[v]))

    # one scalar out of memory: bytes d of a word that starts c after the address (mod 16)
    def ldpart(s, A, l, how, c, d):
        k0 = 0
        while not d >> k0 & 1: k0 += 1
        n = 4 - k0
        if d == 2: k0, n = 1, 1
        elif d in (3, 1): k0, n = 0, 2 if d == 3 else 1
        elif d == 4: k0, n = 2, 1
        elif d == 6 or d == 7 or d == 5: k0, n = 0, 4
        if n == 3: k0, n = 0, 4
        sh = 8 * (4 - k0 - n); post = ' << %d' % sh if sh else ''
        m = mod16(l); fn = {1: 'rgn_l8', 2: 'rgn_l16', 4: 'rgn_l32'}[n]
        if how == 'q' or m is not None:
            off = (c + k0 + (m if how == 'a' else 0)) & 15
            base = lin_const(l)
            if base is not None:
                if off + n <= 16: return '%s(ls + %s)%s' % (fn, cw((base & 0x3FFF0) + off), post)
            if off + n <= 16:
                if m is not None: return '%s(ls + ((%s) + %s & 0x3FFFFu))%s' % (fn, A, cw(off - m), post)
                return '%s(ls + ((%s) & 0x3FFF0u) + %d)%s' % (fn, A, off, post)
            return None
        o = (c + k0) & 15
        if n == 1:
            return '%s(ls + %s)%s' % (fn, '((%s) & 0x3FFFFu)' % A if o == 0 else 'rgn_at(%s, %d)' % (A, o), post)
        if o == 0: return '%sa(ls, %s)%s' % (fn, A, post)
        return '%sr(ls, %s, %d)%s' % (fn, A, o, post)

    def line(s, t): s.out.append('    ' + t)

    def assign(s, v, e, kind):
        """e: an expression of kind S or V"""
        n, k = v.web
        if k == kind: s.line('%s = %s;' % (n, e))
        elif k == 'V': s.line('%s = _mm_cvtsi32_si128((int)(%s));' % (n, e))
        else: s.line('%s = spu_xw(%s);' % (n, e))

    def ex_vec(s, V, n, d):
        """word at byte n of an __m128i, bytes d of it wanted"""
        k0 = 0
        while not d >> k0 & 1: k0 += 1
        if d == 8: return '(uint32_t)_mm_extract_epi8(%s, %d)' % (V, ((n + 3) & 15) ^ 3)
        if d & 3 == 0 and n % 2 == 0: return '(uint32_t)_mm_extract_epi16(%s, %d)' % (V, (((n + 2) & 15) >> 1) ^ 1)
        if n % 4 == 0: return 'spu_xw(%s)' % V if n == 0 else '(uint32_t)_mm_extract_epi32(%s, %d)' % (V, n // 4)
        return None

    def scalar(s, v):
        """the preferred word of v as an expression of scalars, or None"""
        i = v.ins; op = i.op; a = v.args; d = v.dem; S = s.S; im = i.imm
        lo = not d & 3     # only the low half read
        if op == 'a': return '%s + %s' % (S(a[0]), S(a[1]))
        if op == 'ai': return '%s + %s' % (S(a[0]), cw(im))
        if op == 'sf': return '%s - %s' % (S(a[1]), S(a[0]))
        if op == 'sfi': return '%s - %s' % (cw(im), S(a[0]))
        if op == 'and': return '%s & %s' % (S(a[0]), S(a[1]))
        if op == 'or': return '%s | %s' % (S(a[0]), S(a[1])) if a[0] is not a[1] else S(a[0])
        if op == 'xor': return '%s ^ %s' % (S(a[0]), S(a[1]))
        if op == 'nor': return '~(%s | %s)' % (S(a[0]), S(a[1])) if a[0] is not a[1] else '~%s' % S(a[0])
        if op == 'andc': return '%s & ~%s' % (S(a[0]), S(a[1]))
        if op == 'orc': return '%s | ~%s' % (S(a[0]), S(a[1]))
        if op == 'andi': return '%s & %s' % (S(a[0]), cw(im))
        if op == 'ori': return '%s | %s' % (S(a[0]), cw(im)) if im else S(a[0])
        if op == 'xori': return '%s ^ %s' % (S(a[0]), cw(im))
        if op == 'andbi': return '%s & %s' % (S(a[0]), cw((im & 255) * 0x01010101))
        if op == 'iohl': return '%s | %s' % (S(a[0]), cw(im & 0xFFFF))
        if op == 'selb': return 'rgn_sel(%s, %s, %s)' % tuple(S(x) for x in a)
        if op == 'shli': return '%s << %d' % (S(a[0]), im & 63) if im & 63 < 32 else '0u'
        if op == 'rotmi': n = -im & 63; return '%s >> %d' % (S(a[0]), n) if n < 32 else '0u'
        if op == 'rotmai': n = min(-im & 63, 31); return '(uint32_t)((int32_t)%s >> %d)' % (S(a[0]), n)
        if op == 'shl': return 'rgn_shl(%s, %s)' % (S(a[0]), S(a[1]))
        if op == 'rotma': return None
        if op == 'ceq': return 'rgn_b(%s == %s)' % (S(a[0]), S(a[1]))
        if op == 'ceqi': return 'rgn_b(%s == %s)' % (S(a[0]), cw(im))
        if op == 'cgt': return 'rgn_b((int32_t)%s > (int32_t)%s)' % (S(a[0]), S(a[1]))
        if op == 'cgti': return 'rgn_b((int32_t)%s > %d)' % (S(a[0]), im)
        if op == 'clgt': return 'rgn_b(%s > %s)' % (S(a[0]), S(a[1]))
        if op == 'clgti': return 'rgn_b(%s > %s)' % (S(a[0]), cw(im))
        if op == 'mpyu': return '(%s & 0xFFFFu) * (%s & 0xFFFFu)' % (S(a[0]), S(a[1]))
        if op == 'mpyui': return '(%s & 0xFFFFu) * %s' % (S(a[0]), cw(im & 0xFFFF))
        if op == 'mpyh': return '((%s >> 16) * (%s & 0xFFFFu)) << 16' % (S(a[0]), S(a[1]))
        if op == 'mpyhhu': return '(%s >> 16) * (%s >> 16)' % (S(a[0]), S(a[1]))
        if op == 'cg': return '(uint32_t)((uint32_t)(%s + %s) < %s)' % (S(a[0]), S(a[1]), S(a[0]))
        if op == 'addx': return '%s + %s + (%s & 1u)' % (S(a[0]), S(a[1]), S(a[2]))
        if op == 'xshw': return '(uint32_t)(int32_t)(int16_t)%s' % S(a[0])
        if op == 'fsm': return 'rgn_b(%s & 8u)' % S(a[0])
        if d == 8:
            if op == 'ceqbi': return 'rgn_b((uint8_t)%s == %d)' % (S(a[0]), im & 255)
            if op == 'cgtbi': return 'rgn_b((int8_t)%s > %d)' % (S(a[0]), im)
            if op == 'clgtbi': return 'rgn_b((uint8_t)%s > %d)' % (S(a[0]), im & 255)
        if lo:
            if op == 'xsbh': return '(uint32_t)(int32_t)(int8_t)%s' % S(a[0])
            if op == 'ceqhi': return 'rgn_b((uint16_t)%s == %s)' % (S(a[0]), cw(im & 0xFFFF))
            if op == 'cgthi': return 'rgn_b((int16_t)%s > %d)' % (S(a[0]), im)
            if op == 'clgthi': return 'rgn_b((uint16_t)%s > %s)' % (S(a[0]), cw(im & 0xFFFF))
            if op == 'clgth': return 'rgn_b((uint16_t)%s > (uint16_t)%s)' % (S(a[0]), S(a[1]))
            if op == 'ahi': return '%s + %s' % (S(a[0]), cw(im))
            if op == 'sfhi': return '%s - %s' % (cw(im), S(a[0]))
            if op == 'ah': return '%s + %s' % (S(a[0]), S(a[1]))
            if op == 'sfh': return '%s - %s' % (S(a[1]), S(a[0]))
            if op == 'shlhi': return '%s << %d' % (S(a[0]), im & 31) if im & 31 < 16 else '0u'
            if op == 'rothmi': n = -im & 31; return '(uint32_t)(uint16_t)%s >> %d' % (S(a[0]), n) if n < 16 else '0u'
            if op == 'andhi': return '%s & %s' % (S(a[0]), cw(im & 0xFFFF))
        if op == 'rotqbyi' or (op == 'shlqbyi' and (im & 31) <= 12) or (op == 'rotqby' and mod16(a[1].lin) is not None):
            n = im & 15 if op != 'rotqby' else mod16(a[1].lin)
            if n == 0: return S(a[0])
            if a[0].web and a[0].web[1] == 'V' or a[0].c16: return s.ex_vec(s.V(a[0]), n, d)
            return None
        if op == 'rotqmbyi' and (-im & 31) == 0: return S(a[0])
        if op == 'shufb':
            m = mask_const(a[2])
            if m is not None:
                mp = shuf_map(m)[:4]; ks = [k for k in range(4) if d >> k & 1]
                if all(mp[k][0] != 'k' for k in ks) and len({mp[k][0] for k in ks}) == 1:
                    o = {mp[k][1] - k for k in ks}
                    if len(o) == 1:
                        o = o.pop(); x = a[mp[ks[0]][0]]
                        if o == 0: return S(x)
                        if o > 0 and x.web and x.web[1] == 'V': return s.ex_vec(s.V(x), o, d)
        return None

    def vector(s, v):
        """v as an __m128i expression"""
        i = v.ins; op = i.op; a = v.args; im = i.imm; U = s.U
        if op == 'shufb':
            m = mask_const(a[2])
            if m is not None:
                mp = shuf_map(m); d = v.dem
                # words that stay words: a pshufd or a blend, or a byte shuffle of one or two registers
                srcs = {x[0] for k, x in enumerate(mp) if d >> k & 1}
                if len(srcs) == 1 and srcs <= {0, 1} or (srcs <= {0, 1} and a[0] is a[1]):
                    x = a[min(srcs)] if a[0] is not a[1] else a[0]
                    w = []
                    for q in range(4):
                        o = {mp[4 * q + k][1] - k for k in range(4) if d >> (4 * q + k) & 1}
                        w.append(o.pop() if len(o) == 1 else (0 if not o else None))
                    if all(t is not None and t % 4 == 0 and 0 <= t <= 12 for t in w):
                        if w == [0, 0, 0, 0] and x.web and x.web[1] == 'S': return '_mm_set1_epi32((int)%s)' % x.web[0]
                        if w == [0, 4, 8, 12]: return s.V(x)
                        return '_mm_shuffle_epi32(%s, %d)' % (s.V(x), sum((t // 4) << (2 * q) for q, t in enumerate(w)))
                    hm = [0x80] * 16
                    for k in range(16):
                        if d >> k & 1: hm[k ^ 3] = mp[k][1] ^ 3
                    return '_mm_shuffle_epi8(%s, _mm_setr_epi8(%s))' % (s.V(x), ', '.join(str(t if t < 128 else -128) for t in hm))
                if srcs <= {0, 1}:
                    h0 = [0x80] * 16; h1 = [0x80] * 16; same = True
                    for k in range(16):
                        if not d >> k & 1: continue
                        (h0 if mp[k][0] == 0 else h1)[k ^ 3] = mp[k][1] ^ 3
                        if mp[k][0] == 1 and mp[k][1] != k: same = False
                    # an insert of the preferred word
                    pos = [k for k in range(16) if d >> k & 1 and mp[k][0] == 0]
                    if same and len(pos) == 4 and pos[0] % 4 == 0 and [mp[k][1] for k in pos] == [0, 1, 2, 3] and pos == list(range(pos[0], pos[0] + 4)):
                        return '_mm_insert_epi32(%s, (int)%s, %d)' % (s.V(a[1]), s.S(a[0]), pos[0] // 4)
                    if same and len(pos) == 1 and mp[pos[0]][1] == 3: return '_mm_insert_epi8(%s, (int)%s, %d)' % (s.V(a[1]), s.S(a[0]), pos[0] ^ 3)
                    if same and len(pos) == 2 and pos[0] % 2 == 0 and [mp[k][1] for k in pos] == [2, 3]: return '_mm_insert_epi16(%s, (int)%s, %d)' % (s.V(a[1]), s.S(a[0]), (pos[0] >> 1) ^ 1)
                    f = lambda h: '_mm_setr_epi8(%s)' % ', '.join(str(t if t < 128 else -128) for t in h)
                    return '_mm_or_si128(_mm_shuffle_epi8(%s, %s), _mm_shuffle_epi8(%s, %s))' % (s.V(a[0]), f(h0), s.V(a[1]), f(h1))
                if s.R.batch and srcs <= {0, 1, 'k'} and all(mp[k][1] == 0 for k in range(16) if d >> k & 1 and mp[k][0] == 'k'):   # zeros between
                    f = lambda q: '_mm_shuffle_epi8(%s, _mm_setr_epi8(%s))' % (s.V(a[q]), ', '.join(str(mp[k ^ 3][1] ^ 3) if d >> (k ^ 3) & 1 and mp[k ^ 3][0] == q else '-128' for k in range(16)))
                    return '_mm_or_si128(%s, %s)' % (f(0), f(1)) if {0, 1} <= srcs else f(1 if 1 in srcs else 0)
                return 'spu_xv(spu_shufb(%s, %s, spu_xu(%s)))' % (U(a[0]), U(a[1]), cvec(m))
            if s.R.batch and a[0] is a[1]: return 'rgn_shufb1(%s, %s)' % (s.V(a[0]), s.V(a[2]))
        if op == 'ori' and im == 0: return s.V(a[0])
        if op in ('shlqbyi', 'rotqbyi') and im & 31 == 0: return s.V(a[0])
        if s.R.batch and op in ('cuflt', 'csflt'): return 'rgn_%s(%s, %d)' % (op, s.V(a[0]), im)
        if im is not None: return 'spu_xv(spu_%s(%s))' % (op, ', '.join([U(x) for x in a] + [str(im)]))
        if s.R.lanes and op in ('fa', 'fs', 'fm', 'fma', 'fms', 'fnms'):
            l = sum(1 << k for k in range(4) if v.dem >> 4 * k & 15)
            if l != 15: return 'spu_xv(rgn_%s(%s, %d))' % (op, ', '.join(U(x) for x in a), l)
        return 'spu_xv(spu_%s(%s))' % (op, ', '.join(U(x) for x in a))

    def do_store(s, rec):
        i = rec['i']; u = rec['use']; l = rec['ea']; A = s.lc(l, rec)
        if rec.get('save') is not None and not (s.f.root and rec['save'].reg == 0): return
        if 'pieces' not in rec:
            s.line('rgn_sq(ctx, ls, %s, %s);' % (A, s.U(u[-1]))); return
        for q in rec['unk']:   # stores between that are taken to be elsewhere
            s.line('RGN_ELSEWHERE(%s, %s, 0x%X);' % (A, s.tmp_addr(q), i.a))
        for p in rec['pieces']:
            m = p.args[2]; sz = CGEN[m.ins.op]; tv = s.temp(('pv', p), 'uint32_t' if sz < 8 else '__m128i'); pl = cgen_pos(m)
            pc = mod16(pl); mA = mod16(l); fn = {1: 'rgn_s8', 2: 'rgn_s16', 4: 'rgn_s32', 8: 'rgn_s64'}[sz]
            if pc is not None:
                pc &= 16 - sz
                if mA is not None:
                    ca = lin_const(l)
                    at = cw((ca & 0x3FFF0) + pc) if ca is not None else '((%s) + %s & 0x3FFFFu)' % (A, cw(pc - mA))
                else: at = '((%s) & 0x3FFF0u) + %d' % (A, pc)
            else:
                c = mod16(lin_sub(pl, l))
                if c == 0 and not any(aligned_root(r) and k & 15 for r, k in lin_sub(pl, l).items() if r is not None): at = '((%s) & 0x%Xu)' % (A, 0x3FFFF & ~(sz - 1))
                else: at = '((%s) & 0x3FFF0u) + %s' % (A, s.temp(('pp', p), 'uint32_t'))
            s.line('%s(ls + %s, %s);' % (fn, at, tv))

    def tmp_addr(s, rec): return s.temp(('sa', rec['i'].a), 'uint32_t')

    def body(s):
        f = s.f; R = s.R
        s.webs(); s.extracts()
        # shufbs that live only in partial stores
        piece = set(); chk = set()
        for b in f.order:
            for rec in f.blocks[b]['v']:
                if 'pieces' in rec:
                    piece.update(rec['pieces'])
                    for q in rec['unk']: chk.add(q['i'].a)
        order = sorted(f.blocks); quicks = {}; hand = s.hands()

        def L(b, t): return ('H%05X' if (b, t) in hand else 'L%05X') % t
        for b in f.order:
            for rec in f.blocks[b]['v']:
                if rec['i'].op == 'swret' and quick(rec): quicks[quick(rec)[0]] = 1
        for z in ([f.entryv[0]] if f.entryv[0].c16 is not None else []) + f.zero:
            for w in sorted((z.extra or {}).get('into', ())): s.line('%s = %s;' % (w[0], '0u' if w[1] == 'S' else '_mm_setzero_si128()') if not any(z.c16) else '%s = %s;' % (w[0], cw(words(z.c16)[0]) if w[1] == 'S' else cvec(z.c16)))
        for n, b in enumerate(order):
            B = f.blocks[b]
            s.out.append('L%05X: RGN_COV(0x%X);' % (b, b))
            for rec in B['v']:
                i = rec['i']; op = i.op; u = rec['use']; v = rec['d']
                if op in ('nop',): continue
                if op == 'fence': s.line('spu_arch_fence();'); continue
                if v in quicks: s.line('%s = %s;' % (s.temp(('br', v), 'uint32_t'), s.S(v.args[2])))
                if v is not None:
                    if v in piece:
                        m = v.args[2]; sz = CGEN[m.ins.op]
                        if sz < 8: s.line('%s = %s;' % (s.temp(('pv', v), 'uint32_t'), s.S(v.args[0])))
                        else: s.line('%s = %s;' % (s.temp(('pv', v), '__m128i'), s.V(v.args[0])))
                        if mod16(cgen_pos(m)) is None:
                            s.line('%s = %s;' % (s.temp(('pp', v), 'uint32_t'), s.temp(('mp', m), 'uint32_t')))
                    if v.kind == 'def' and v.ins.op in CGEN and mod16(cgen_pos(v)) is None:
                        x = v.args
                        if all(q.c16 is not None or q.web for q in x):
                            s.line('%s = (%s) & %du;' % (s.temp(('mp', v), 'uint32_t'), '%s + %s' % (s.S(x[0]), cw(v.ins.imm) if v.ins.imm is not None else s.S(x[1])), 16 - CGEN[v.ins.op]))
                    if v.c16 is not None:
                        for w in sorted((v.extra or {}).get('into', ())):
                            s.line('%s = %s;' % (w[0], cw(words(v.c16)[0]) if w[1] == 'S' else cvec(v.c16)))
                        continue
                    if not v.dem: continue
                    s.define(v, rec); continue
                if op in STORES:
                    if i.a in chk: s.line('RGN_NOTE(%s = %s);' % (s.tmp_addr(rec), s.lc(rec['ea'], rec)))
                    s.do_store(rec)
                elif op == 'br': s.line('goto %s;' % L(b, i.tgt))
                elif op in ('brz', 'brnz'): s.line('if (%s %s 0u) goto %s;' % (s.S(u[0]), '==' if op == 'brz' else '!=', L(b, i.tgt)))
                elif op in ('brhz', 'brhnz'): s.line('if ((uint16_t)%s %s 0u) goto %s;' % (s.S(u[0]), '==' if op == 'brhz' else '!=', L(b, i.tgt)))
                elif op == 'heqi': s.line('if (__builtin_expect(%s == %s, 0)) { rgn_halt(ctx, 0x%X); %s }' % (s.S(u[0]), cw(i.imm), i.a, s.ret(None)))
                elif op == 'wrch':
                    s.line('spu_wrch%s(ctx, %s, spu_make_preferred_u32(%s));' % ('' if i.ch in ('MFC_Cmd', 'MFC_WrTagUpdate') else '_k', i.ch, s.S(u[0])))
                    if i.ch == 'MFC_Cmd': s.line('ls = ctx->ls;')
                elif op == 'intr':
                    s.line('ctx->int_enable = %d;' % (i.note != 'd'))
                elif op == 'intrc':
                    s.line('if (%s%s %s 0u) ctx->int_enable = %d;' % ('(uint16_t)' if 'h' in i.note else '', s.S(u[0]), '!=' if 'n' in i.note else '==', i.on))
                elif op == 'call': s.call(rec)
                elif op == 'tail': s.irq(i); s.call(rec); s.line(s.ret(rec))
                elif op == 'switch':
                    s.irq(i); s.line('switch (%s & 0x3FFFFu) { %s default: rgn_halt(ctx, 0x%X); %s }' % (s.S(u[0]), ' '.join('case 0x%X: goto %s;' % (t, L(b, t)) for t in dict.fromkeys(R.jumps[i.a])), i.a, s.ret(None)))
                elif op == 'ret': s.irq(i); s.line(s.ret(rec))
                elif op == 'icall':
                    if len(B['succ']) == 1: s.line('goto %s;' % L(b, B['succ'][0]))
                    else: s.line('switch (%s & 0x3FFFFu) { %s default: rgn_halt(ctx, 0x%X); %s }' % (s.S(u[0]), ' '.join('case 0x%X: goto %s;' % (t, L(b, i.a | (k + 1) << 20)) for k, t in enumerate(R.icall[f.entry, i.a])), i.a, s.ret(None)))
                elif op == 'swret':
                    q = quick(rec); go = lambda t: s.ret(rec) if t is None else 'goto %s;' % L(b, t)
                    s.irq(i)
                    if q: s.line('if (%s) { %s } else { %s }' % (s.temp(('br', q[0]), 'uint32_t'), go(q[2]), go(q[1])))
                    elif R.auto[f.entry, i.a] == [None]: s.line(s.ret(rec))
                    else: s.line('switch (%s & 0x3FFFFu) { %s default: %s }' % (s.S(u[-1]), ' '.join('case 0x%X: goto %s;' % (t, L(b, t)) for t in R.auto[f.entry, i.a] if t is not None), s.ret(rec) if None in R.auto[f.entry, i.a] else 'rgn_halt(ctx, 0x%X); %s' % (i.a, s.ret(None))))
                elif op in ('retz', 'retnz', 'rethz', 'rethnz'):
                    s.line('if (%s%s %s 0u) { %s%s }' % ('(uint16_t)' if 'h' in op else '', s.S(u[0]), '==' if op[-2:] in ('tz', 'hz') else '!=', s.irq(i, False), s.ret(rec)))
                else: raise SystemExit('emit: %s' % i)
            t = B['succ']; last = B['ins'][-1].op
            if t and last not in ('br', 'switch', 'swret', 'icall') :
                nxt = B['ins'][-1].a + 4 if last not in ('link', 'intr', 'intrc') else t[0]
                if last in ('link', 'intr', 'intrc') or n + 1 >= len(order) or order[n + 1] != nxt or (b, nxt) in hand: s.line('goto %s;' % L(b, nxt))
        for t in sorted({t for _, t in hand}):
            h = R.hand[t]; v = f.blocks[t]['in']; a = ['ctx', 'ls'] + [s.V(v[r]) if k == 'v' else s.S(v[r]) for r, k in h['in']] + ['&' + x for x in h['outv']]
            s.out.append('H%05X: if (%s(%s)) goto L%05X; goto L%05X;' % (t, h['name'], ', '.join(a), h['to'], t))

    def hands(s):
        """the edges into the loops done by hand; what is read after them must be there"""
        f = s.f; hand = set(); here = [t for t in s.R.hand if t in f.blocks]
        if not here: return hand
        dom = {b: set(f.order) for b in f.order}; dom[f.entry] = {f.entry}; ch = True
        while ch:
            ch = False
            for b in f.order:
                if b == f.entry: continue
                d = {b} | set.intersection(*(dom[p] for p in f.blocks[b]['pred'] if p in dom))
                if d != dom[b]: dom[b] = d; ch = True
        at = {id(rec): b for b in f.order for rec in f.blocks[b]['v']}; use = collections.defaultdict(set)   # value -> blocks that read it
        for x, us in s.users.items():
            for how, w, n in us:
                if how == 'phi': use[x] |= {p for p, y in zip(f.blocks[w.blk]['pred'], w.args) if y is x}
                elif how == 'arg': use[x].add(w.blk)
                else: use[x].add(at[id(w)])
        # the variables a value is in; a constant is in those of the phis it goes into only
        def names(x): return ([x.web] if x.web and x.dem else []) if x.c16 is None else sorted((x.extra or {}).get('into', ()))
        for t in here:
            h = s.R.hand[t]; to = h['to']; v = f.blocks[t]['in']
            for p in f.blocks[t]['pred']:
                if t not in dom[p]: hand.add((p, t))
            if t == f.entry: raise SystemExit('--hand %X: the entry' % t)
            outs = set()
            loop = any(t in dom[p] for p in f.blocks[t]['pred']); h['outv'] = []
            for r, k in h['out']:
                x = v[r] if loop else f.blocks[to]['in'][r]
                if loop and (x.c16 is not None or x.kind != 'phi' or x.blk != t): raise SystemExit('--hand %X: r%d does not change in the loop' % (t, r))
                w = names(x)
                if len(w) != 1 or w[0][1] != {'s': 'S', 'v': 'V'}[k]: raise SystemExit('--hand %X: r%d is %s' % (t, r, w))
                outs.add(w[0][0]); h['outv'].append(w[0][0])
            def same(x):                    # a phi of itself, by way of others in the loop
                seen = {x}; st = [y for p, y in zip(f.blocks[t]['pred'], x.args) if t in dom[p]]
                while st:
                    y = st.pop()
                    if y in seen: continue
                    if y.kind != 'phi' or t not in dom[y.blk] or y.blk == t: return False
                    seen.add(y); st += y.args
                return True
            def kept(y):                    # the register's value on the way in
                seen = set(); st = [y]
                while st:
                    y = st.pop()
                    if y in seen or y.kind == 'entry' or t not in dom[y.blk]: continue
                    if y.kind != 'phi' or (y.blk == t and not same(y)): return False
                    seen.add(y)
                    if y.blk != t: st += y.args
                return True
            for r, x in v.items():          # the loop's other registers must be dead after a part of its passes: set anew by the lifted ones
                if not h['whole'] and x.kind == 'phi' and x.blk == t and x.dem and x.c16 is None and x.web[0] not in outs and not same(x): raise SystemExit('--hand %X: r%d changes in the loop too' % (t, r))
            for x in f.vals:
                if all(w[0] in outs for w in names(x)): continue
                b0 = x.blk if x.kind != 'entry' else f.entry
                if x.kind == 'phi' and b0 == to and not all((y.web and y.web[0] in outs) or kept(y) for q, y in zip(f.blocks[to]['pred'], x.args) if t in dom[q]):
                    raise SystemExit('--hand %X: r%d joins at %X' % (t, x.reg, to))
                if b0 in dom[t] and b0 != t: continue       # there before the loop
                seen = set(); st = [to]; live = False       # read from `to` on, before it is set?
                while st:
                    b = st.pop()
                    if b in seen: continue
                    seen.add(b)
                    if b == b0: continue
                    if b in use[x]: live = True; break
                    st += f.blocks[b]['succ']
                if live and b0 != to: raise SystemExit('--hand %X: %s is read after %X' % (t, x, to))
        return hand

    def irq(s, i, out=True):
        """a branch that switches the interrupts when it is taken"""
        if i.note not in (None, '', 'd', 'e'): raise SystemExit('the interrupt bits at %X' % i.a)
        t = 'ctx->int_enable = %d;' % (i.note != 'd') if i.note else ''
        if out and t: s.line(t)
        return t + ' ' * bool(t)

    def ret(s, rec):
        o = []
        if rec is not None:
            for r in s.f.xout:
                v = rec['rv'][r]; k = 'V' if s.R.X[s.f.entry][r] & ~W0 else 'S'
                o.append('*o%d = %s;' % (r, s.V(v) if k == 'V' else s.S(v)))
        return ' '.join(o + ['return;'])

    def call(s, rec):
        i = rec['i']; g = s.R.F[i.tgt]
        if i.note == 'guess':
            to = s.S(rec['use'][0]); s.line('if (__builtin_expect((%s & 0x3FFFCu) != 0x%Xu, 0)) {' % (to, g.entry))
            s.lifted(s.R.F[INDIRECT], rec, g.xout); s.line('} else {'); s.call_to(g, rec); s.line('}'); return
        if isinstance(g, Ind) and g.fns:
            s.line('switch (%s & 0x3FFFFu) {' % s.S(rec['use'][0]))
            for t in g.fns:
                h = s.R.F[t]; n = [r for r, v in rec['cout'].items() if v.dem and r not in h.xout]
                if n: raise SystemExit('%X leaves %s as they are' % (t, n))
                if any(r not in rec['cin'] for r in h.ein): raise SystemExit('%X takes %s' % (t, sorted(h.ein)))
                if any(r >= 80 for r in h.mod): raise SystemExit('%X changes %s' % (t, sorted(r for r in h.mod if r >= 80)))
                s.line('case 0x%X:' % t); s.call_to(h, rec); s.line('break;')
            s.line('default:')
        s.call_to(g, rec)
        if isinstance(g, Ind) and g.fns: s.line('}')

    def lifted(s, g, rec, back):
        """the lifted code's function g: its arguments into the context, the registers of back out of it"""
        i = rec['i']; to = s.S(rec['use'][0]) if g.entry in (None, INDIRECT) else None
        for r in sorted(g.ein): s.line('spu_xst(ctx, %d, %s);' % (r, s.V(rec['cin'][r])))
        if not g.direct: fn = 'rgn_lifted(ctx, %s' % ('0x%X' % g.entry if to is None else to + (' & 0x3FFFCu' if g.entry == INDIRECT else ' & 0x3FFFFu'))
        elif to is None: fn = 'rgn_direct(ctx, %s%08X' % (s.R.lift, g.entry)
        else: fn = 'rgn_icall(ctx, %s' % to
        s.line('%s, 0x%X); ls = ctx->ls;' % (fn, i.a + 4))
        for r in sorted(back):
            v = rec['cout'].get(r)
            if v is not None and v.dem: s.assign(v, 'spu_xld(ctx, %d)' % r, 'V')

    def call_to(s, g, rec):
        a = ['ctx', 'ls']; post = []
        if isinstance(g, Step):
            for r, k in g.ins: a.append(s.S(rec['cin'][r]) if k == 's' else s.V(rec['cin'][r]))
            for r, k in g.outs:
                v = rec['cout'][r]
                if k == 's' and v.dem & ~W0: raise SystemExit('step %X: all of r%d is read' % (g.at, r))
                t = s.temp(('co', k, r), '__m128i' if k == 'v' else 'uint32_t'); a.append('&' + t)
                if v.dem: post.append((v, t, 'V' if k == 'v' else 'S'))
            s.line('%s(%s);' % (g.name, ', '.join(a)))
            for v, t, k in post: s.assign(v, t, k)
            return
        if isinstance(g, Ext): s.lifted(g, rec, g.mod); return
        for r in sorted(g.ein):
            v = rec['cin'][r]; a.append(s.V(v) if g.ein[r] & ~W0 else s.S(v))
        for r in g.xout:
            v = rec['cout'][r]; k = 'V' if s.R.X[g.entry][r] & ~W0 else 'S'
            t = s.temp(('co', k, r), '__m128i' if k == 'V' else 'uint32_t'); a.append('&' + t)
            if v.dem: post.append((v, t, k))
        s.line('%s_%05X(%s); ls = ctx->ls;' % (s.P, g.entry, ', '.join(a)))
        for v, t, k in post: s.assign(v, t, k)

    def define(s, v, rec):
        i = v.ins; op = i.op
        if op in LOADS:
            l = v.extra['ea']; A = s.lc(l, rec)
            if v.extra['vec']:
                if v.web[1] == 'V': s.line('%s = spu_xv(rgn_lq(ctx, ls, %s));' % (v.web[0], A))
                else: s.line('%s = %s;' % (v.web[0], s.ldpart(A, l, 'q', 0, v.dem)))
            for w, (how, c) in v.extra['ex'].items():
                e = s.ldpart(A, l, how, c, w.dem)
                if e is None: e = 'spu_xw(spu_xv(spu_rotqbyi(rgn_lq(ctx, ls, %s), %d)))' % (A, c)
                s.line('%s = %s;' % (s.temp(('ex', w), 'uint32_t'), e))
            return
        if op == 'rchcnt': s.assign(v, 'spu_rchcnt(ctx, %s)' % i.ch, 'S'); return
        if op == 'rdch':
            if i.ch == 'SPU_RdMachStat': e = '(uint32_t)(ctx->int_enable != 0)'
            else: e = 'spu_rdch%s(ctx, %s)._u32[0]' % ('_k' if i.ch in ('MFC_RdTagStat', 'MFC_RdAtomicStat') else '', i.ch)
            s.assign(v, e, 'S'); return
        if ('ex', v) in s.tmp or (v.args and v.args[0].kind == 'def' and v.args[0].ins.op in LOADS and v.args[0].extra and v in v.args[0].extra.get('ex', {})):
            s.assign(v, s.temp(('ex', v), 'uint32_t'), 'S'); return
        if op in CGEN and mask_const(v) is None:
            # still a mask somewhere
            if all(h == 'arg' and w in s.pieces_only for h, w, n in s.users[v]): return      # (a mask kept for a loop's first pass is a use too)
        if v.web[1] == 'S':
            e = s.scalar(v)
            if e is not None: s.assign(v, e, 'S'); return
        s.assign(v, s.vector(v), 'V')


# ---- --batch: one range test for a run of float operations ----
ARITH = re.compile(r'^(\w+) = (spu_xw\(|)spu_xv\(spu_(fa|fs|fm|fma|fms|fnms)\((.*)\)\);$')
NAME = re.compile(r'[A-Za-z_]\w*'); RUNS = [0]


def split_args(t):
    o = []; d = 0; b = 0
    for k, c in enumerate(t):
        d += c == '('; d -= c == ')'
        if c == ',' and not d: o.append(t[b:k].strip()); b = k + 1
    o.append(t[b:].strip()); return o


def batch(lines, types):
    """The float helpers do an operation with one host instruction, look whether the result has left the host's range and
    then do it again exactly. Here a run of them is done with the host's instructions, the largest magnitude is kept, and
    one test at the end (before anything made from them is stored, used as an address or in a branch) tells if all were in
    range: if not, the run's operations are done again with the helpers, from the same inputs. Loads are not repeated.
    A result that only goes into other float operations keeps a -0 (the SPU has none; no other bit can come of it).
    The few operations after an estimate (1/x, 1/sqrt) are tested one by one: the estimate of 0 is out of range, and lanes
    with nothing in them often are 0."""
    def parse(l):
        t = l.strip(); it = dict(t=t, d=None, use=[], k='stop')
        m = re.match(r'^(\w+) = (.*);$', t)
        if m and m.group(1) in types:
            e = m.group(2); it['d'] = m.group(1); it['use'] = [n for n in dict.fromkeys(NAME.findall(e)) if n in types]
            w = set(NAME.findall(e))
            if 'ls' in w or 'ctx' in w: it['k'] = 'load' if any(n.startswith('rgn_l') for n in w) and not any('ch' in n and n.startswith('spu_') for n in w) else 'stop'
            else: it['k'] = 'pure'
            a = ARITH.match(t)
            if a:
                x = split_args(a.group(4)[:-1] if a.group(2) else a.group(4))
                if all(q.startswith('spu_xu(') and q.endswith(')') and len(split_args(q)) == 1 for q in x):
                    it['k'] = 'float'; it['op'] = a.group(3); it['w'] = bool(a.group(2)); it['a'] = [q[7:-1] for q in x]
        elif re.match(r'^rgn_s(q|8|16|32|64)\(', t) or t.startswith('RGN_'):
            it['k'] = 'store'; it['use'] = [n for n in dict.fromkeys(NAME.findall(t)) if n in types]
        return it
    I = [parse(l) for l in lines]
    risk = {}; more = True           # how many operations on from an estimate
    while more:
        more = False
        for it in I:
            if not it['d'] or it['k'] not in ('pure', 'float'): continue
            r = 2 if re.search(r'spu_(fi|frest|frsqest)\(', it['t']) else max([risk.get(x, 0) for x in it['use']] + [0]) - (it['k'] == 'float')
            if r > risk.get(it['d'], 0): risk[it['d']] = r; more = True
    for it in I:
        if it['k'] == 'float' and any(risk.get(x) for x in it['use']): it['k'] = 'pure'; it['solo'] = True
    other = set()                    # read by something that is no float operation
    for l, it in zip(lines, I):
        if it['k'] == 'float' or 'solo' in it: continue
        n = NAME.findall(it['t']); n = n[1:] if it['d'] else n
        other.update(x for x in n if x in types)
    out = []; g = []; taint = set()

    def text(it, exact, ren):
        f = lambda t: NAME.sub(lambda m: ren.get(m.group(0), m.group(0)), t)
        if it['k'] != 'float' and 'solo' not in it: return f(it['t'].split(' = ', 1)[1])
        if exact or 'solo' in it: e = 'rgn_o_%s(%s)' % (it['op'], ', '.join(f(x) for x in it['a']))
        else: e = 'rgn_%s_%s(&far, %s)' % ('f' if it['d'] in other else 'g', it['op'], ', '.join(it['a']))
        return ('spu_xw(%s)' % e if it['w'] else e) + ';'

    def line(it): return '%s = %s' % (it['d'], text(it, False, {})) if it['k'] == 'float' or 'solo' in it else it['t']

    def flush():
        if not taint:
            out.extend('    ' + line(it) for it in g); g.clear(); return
        first = next(k for k, it in enumerate(g) if it['k'] == 'float')
        out.extend('    ' + line(it) for it in g[:first]); del g[:first]
        last = max(k for k, it in enumerate(g) if it['redo']); tail = g[last + 1:]; del g[last + 1:]
        ver = collections.Counter(); redo = {}; final = collections.Counter(it['d'] for it in g if it['d'])
        save = {}; again = []; local = {}
        for k, it in enumerate(g):
            if it['redo']:
                ren = {}
                for x in it['use']:
                    v = ver[x]
                    if v == final[x]: continue
                    if redo.get((x, v)): ren[x] = '%s_r%d' % (x, v)
                    else: ren[x] = save.setdefault((x, v), '%s_s%d' % (x, v))
                rhs = text(it, True, ren)
            if it['d']:
                ver[it['d']] += 1; v = ver[it['d']]; redo[it['d'], v] = it['redo']
                if it['redo']:
                    if v == final[it['d']]: again.append('%s = %s' % (it['d'], rhs))
                    else: again.append('const %s %s_r%d = %s' % (types[it['d']], it['d'], v, rhs))
        ver = collections.Counter(); keep = lambda x, v: ['    const %s %s = %s;' % (types[x], save[x, v], x)] if (x, v) in save else []
        out.append('    { __m128i far = _mm_setzero_si128();')
        for x in sorted({x for x, v in save if v == 0}): out.extend(keep(x, 0))
        for it in g:
            out.append('    ' + line(it))
            if it['d']: ver[it['d']] += 1; out.extend(keep(it['d'], ver[it['d']]))
        out.append('    if (RGN_FAR(far)) { RGN_AGAIN(%d);' % RUNS[0]); RUNS[0] += 1
        out.extend('        ' + t for t in again)
        out.append('    } }')
        out.extend('    ' + line(it) for it in tail)
        g.clear(); taint.clear()

    for l, it in zip(lines, I):
        if it['k'] == 'stop' or l.startswith('L'):
            flush(); out.append(l); continue
        hit = any(x in taint for x in it['use'])
        if hit and it['k'] in ('load', 'store'): flush(); hit = False
        it['redo'] = it['k'] == 'float' or (hit and it['k'] == 'pure'); g.append(it)
        if it['d']: (taint.add if it['redo'] else taint.discard)(it['d'])
        # a value made again that is written over: the run still has to be tested for the others
        if not taint and any(x['redo'] for x in g): taint.add(None)
    flush()
    return out


def main():
    import argparse
    ap = argparse.ArgumentParser(); ap.add_argument('state'); ap.add_argument('root'); ap.add_argument('prefix')
    ap.add_argument('--jump', action='append', default=[]); ap.add_argument('--consts', default='0-0'); ap.add_argument('--own', action='append', default=[])
    ap.add_argument('--ext', action='append', default=[]); ap.add_argument('--out', default='3'); ap.add_argument('-v', action='store_true')
    ap.add_argument('--lqa', action='store_true'); ap.add_argument('--args', default=''); ap.add_argument('--left', default='0'); ap.add_argument('--self', default='')
    ap.add_argument('--tails', action='store_true'); ap.add_argument('--tail', action='append', default=[]); ap.add_argument('--guess', action='append', default=[])
    ap.add_argument('--lift', default=''); ap.add_argument('--direct', action='append', default=[]); ap.add_argument('--test-putback', action='store_true')
    ap.add_argument('--icall', action='append', default=[]); ap.add_argument('--idirect', action='append', default=[])
    ap.add_argument('--entry', action='append', default=[]); ap.add_argument('--hand', action='append', default=[]); ap.add_argument('--step', action='append', default=[])
    ap.add_argument('--lanes', action='store_true'); ap.add_argument('--batch', action='store_true')
    ap.add_argument('--insert', action='append', default=[])   # with_inserts() below
    o = ap.parse_args()
    ls = open(o.state, 'rb').read()[2048:2048 + 262144]; roots = [int(x, 16) for x in o.root.split(',')]; root = roots[0]
    args_ = {int(x) for x in o.args.split(',')} if o.args else None; left = int(o.left, 16).to_bytes(4, 'big') * 4
    jumps = {int(j.split('=')[0], 16): [int(t, 16) for t in j.split('=')[1].split(',')] for j in o.jump}
    own = {int(x, 16) for x in o.own}
    R = Region(ls, root, jumps, tuple(int(x, 16) for x in o.consts.split('-')))
    R.lqa = o.lqa; R.batch = o.batch; R.lanes = o.lanes; R.lift = o.lift
    nums = lambda q, base=10: [int(x, base) for x in q.split(',') if x]
    regs = lambda q: [(int(x[:-1]), x[-1]) for x in q.split(',') if x]
    pairs = lambda q: {int(x.split('=')[0], 16): x.split('=')[1] for x in q}
    R.tail = {a: int(e, 16) for a, e in pairs(o.tail).items()}; R.guess = {a: int(e, 16) for a, e in pairs(o.guess).items()}; entry_call = pairs(o.entry)
    for q, direct in ((o.ext, False), (o.direct, True)):
        for x in q:
            e, a = x.split('='); e = INDIRECT if e == 'reg' and not direct else int(e, 16); R.ext[e] = R.F[e] = Ext(e, nums(a), direct)
    if R.guess and INDIRECT not in R.ext: raise SystemExit('--guess without --ext reg')
    for q, direct in ((o.icall, False), (o.idirect, True)):
        for x in q:
            e, a = x.split('='); a, fns = (a + ':').split(':')[:2]
            for e in nums(e, 16): R.F[-e] = Ind(e, nums(a), nums(fns, 16), direct)
    if o.self:
        if len(roots) > 1: raise SystemExit('--self with several roots')
        R.ext[SELF] = R.F[SELF] = Ext(root, nums(o.self))
    for x in o.hand:
        m = re.fullmatch(r'([0-9A-Fa-f]+)=(\w+!?)>([0-9A-Fa-f]+):([0-9sv,]*):([0-9sv,]*)', x)
        if not m: raise SystemExit('--hand %s' % x)
        R.hand[int(m[1], 16)] = dict(name=m[2].rstrip('!'), whole=m[2][-1] == '!', to=int(m[3], 16), **{'in': regs(m[4]), 'out': regs(m[5])})
    for x in o.step:
        e, a = x.split('='); n, a, b = (a + ':').split(':')[:3]; e = int(e, 16); k = R.steps[e] = -(e + (1 << 20)); R.F[k] = Step(e, n, regs(a), regs(b))
    # registers from 80 on that a lifted function is given: the root's caller's, put back at its end
    keep = sorted({r for g in R.F.values() if isinstance(g, Ext) and not isinstance(g, Step) for r in g.ein if r >= 80})
    if o.tails:   # the functions that are called; a branch to one of them is a call, then
        n = -1
        while n != len(R.tails):
            n = len(R.tails); st = list(roots); seen = set()
            while st:
                e = st.pop()
                if e in seen or e in R.ext: continue
                seen.add(e); c = build_cfg(R, e).calls; R.tails |= c; st += c
    # the call graph, callees first
    order = []; st = {}

    def visit(e):
        if st.get(e) == 1: raise SystemExit('recursion at %X' % e)
        if e in st: return
        st[e] = 1
        while True:
            f = build_cfg(R, e)
            for c in sorted(f.calls): visit(c)
            f.root = e in roots
            build_ssa(R, f); forms(R, f)
            if not resolve(R, f): break
        st[e] = 2; R.F[e] = f; order.append(e)
        if not f.root and any(rec['i'].op == 'swret' for b in f.order for rec in f.blocks[b]['v']):
            f.entryv[0].c16 = bytes(16)     # only told from the other targets: any value that is none of them
        if args_ is not None:
            for r, v in f.entryv.items():
                if 2 <= r < 80 and (r not in args_ if f.root else r == 2 or r > 10) and v.c16 is None:
                    v.c16 = left; f.zero.append(v)
        saves(R, f); partial_stores(R, f)
        # what may be read of the caller's registers
        f.uses_in = set(f.regs); f.ein = {}
    while True:
        for e in roots: visit(e)
        c = set().union(*[R.F[e].calls for e in order])
        if not o.tails or c <= R.tails: break
        R.tails |= c        # (calls that only resolve() has found)
        for e in order: del R.F[e]
        order.clear(); st.clear()
    for e in order:   # every load's address
        f = R.F[e]
        for b in f.order:
            for rec in f.blocks[b]['v']:
                if rec['i'].op in LOADS and rec['d'].extra is None: rec['d'].extra = dict(ea=ea(rec), rec=rec)
    R.X = {e: collections.defaultdict(int) for e in order}
    for e in roots:
        for r in o.out.split(','):
            if r: R.X[e][int(r)] = ALL
        lost = [r for r in R.F[e].mod if r >= 80 and not R.X[e][r]]
        if lost: print('%X: changed and not given back: %s' % (e, lost), file=sys.stderr)
    ch = True; n = 0
    while ch:
        ch = False; n += 1
        for e in order[::-1]:
            f = R.F[e]
            if demands(R, f, R.X[e]): ch = True
            for r, v in f.entryv.items():
                if v.dem and f.ein.get(r, 0) != v.dem: f.ein[r] = v.dem; ch = True
            for b in f.order:
                for rec in f.blocks[b]['v']:
                    if rec['i'].op in ('call', 'tail'):
                        t = rec['i'].tgt
                        if t in R.ext: continue
                        for t in (t,) if t > 0 else R.F[t].fns:
                            for r, v in rec['cout'].items():
                                if v.dem & ~R.X[t][r]: R.X[t][r] |= v.dem; ch = True
    out = []
    for e in order: R.F[e].xout = sorted(r for r, d in R.X[e].items() if d and (r in R.F[e].mod or e in roots))
    for e in order:
        f = R.F[e]; E = Emit(R, f, o.prefix); E.pieces_only = set()
        for b in f.order:
            for rec in f.blocks[b]['v']:
                if 'pieces' in rec:
                    for p in rec['pieces']:
                        if not p.dem: E.pieces_only.add(p)
        if e in own:
            out.append('/* ---- %05X: by hand, included before this ---- */' % e); continue
        E.body()
        args = ['spu_context* ctx', 'uint8_t* ls'] + ['%s r%d_in' % ('__m128i' if f.ein[r] & ~W0 else 'uint32_t', r) for r in sorted(f.ein)]
        args += ['%s* o%d' % ('__m128i' if R.X[e][r] & ~W0 else 'uint32_t', r) for r in f.xout]
        n_ins = sum(1 + (i.op == 'tail' and (i.a in R.tail or i.tgt < INDIRECT)) for b in f.blocks.values() for i in b['ins'])     # (a tail call by an option: a call and a return)
        out.append('/* ---- %05X: %d instructions ---- */' % (e, n_ins))
        out.append('static __attribute__((noinline)) void %s_%05X(%s)\n{' % (o.prefix, e, ', '.join(args)))
        S = [n for n, k in E.decl.items() if k == 'S'] + [n for n, t in E.tmp.values() if t == 'uint32_t']
        V = [n for n, k in E.decl.items() if k == 'V'] + [n for n, t in E.tmp.values() if t == '__m128i']
        for i in range(0, len(S), 24): out.append('    uint32_t ' + ', '.join(x + ' = 0' for x in S[i:i + 24]) + ';')
        for i in range(0, len(V), 12): out.append('    __m128i ' + ', '.join(x + ' = _mm_setzero_si128()' for x in V[i:i + 12]) + ';')
        for r in sorted(f.ein):
            v = f.entryv[r]
            if v.web:
                k = 'V' if f.ein[r] & ~W0 else 'S'
                out.append('    %s = %s;' % (v.web[0], 'r%d_in' % r if v.web[1] == k else ('_mm_cvtsi32_si128((int)r%d_in)' % r if k == 'S' else 'spu_xw(r%d_in)' % r)))
        if e in entry_call: out.append('    (void)%s(ctx); ls = ctx->ls;' % entry_call[e])
        if f.order[0] != min(f.blocks): out.append('    goto L%05X;' % f.entry)
        out += batch(E.out, dict([(n, 'uint32_t') for n in S] + [(n, '__m128i') for n in V])) if o.batch else E.out
        out.append('}')
    print('/* made by tools/spu_region.py (root %s, prefix %s): do not edit */' % (', '.join('0x%05X' % e for e in roots), o.prefix))
    print('#include "spu_region.h"')
    print('\n'.join(out))
    # their old values into constants, and back
    kn = 's' if o.test_putback else 'k'; kept = ', '.join('%s%d = spu_xld(ctx, %d)' % (kn, r, r) for r in keep), ' '.join('spu_xst(ctx, %d, %s%d);' % (r, kn, r) for r in keep)
    print('#ifdef RGN_TEST   /* each function on its own */')
    for e in order:
        g = R.F[e]; X = R.X[e]
        print('static void %s_t_%05X(spu_context* ctx)\n{' % (o.prefix, e))
        a = ['ctx', 'ctx->ls'] + ['spu_xld(ctx, %d)' % r if g.ein[r] & ~W0 else 'ctx->gpr[%d]._u32[0]' % r for r in sorted(g.ein)]
        for r in g.xout: print('    %s o%d;' % ('__m128i' if X[r] & ~W0 else 'uint32_t', r)); a.append('&o%d' % r)
        if keep and o.test_putback: print('    const __m128i lr = spu_xld(ctx, 0), sp = spu_xld(ctx, 1), %s;' % kept[0])
        print('    %s_%05X(%s);' % (o.prefix, e, ', '.join(a)))
        if keep and o.test_putback: print('    spu_xst(ctx, 0, lr); spu_xst(ctx, 1, sp); %s' % kept[1])
        for r in g.xout: print('    spu_xst(ctx, %d, o%d);' % (r, r) if X[r] & ~W0 else '    ctx->gpr[%d]._u32[0] = o%d;' % (r, r))
        print('}')
    print('static const struct { uint32_t entry; void (*fn)(spu_context*); struct { uint8_t r; uint16_t bytes; } in[24], out[4]; } %s_tests[] = {' % o.prefix)
    for e in order:
        g = R.F[e]
        print('    { 0x%X, %s_t_%05X, { %s }, { %s } },' % (e, o.prefix, e, ', '.join('{ %d, 0x%X }' % (r, g.ein[r]) for r in sorted(g.ein)), ', '.join('{ %d, 0x%X }' % (r, R.X[e][r]) for r in g.xout)))
    print('};\n#endif')
    # the constants of the module it has built in
    cs = sorted(R.used_consts)
    runs = []
    for c in cs:
        # --lqa: none between them, a variable of the module's own may lie there
        if runs and c - runs[-1][-1] <= (0x10 if o.lqa else 0x20): runs[-1] += list(range(runs[-1][-1] + 16, c + 16, 16))
        else: runs.append([c])
    for r in runs: print('static const uint8_t %s_K%X[%d] = {%s};' % (o.prefix, r[0], 16 * len(r), ', '.join('0x%02X' % x for x in ls[r[0]:r[-1] + 16])))
    same = ' || '.join('memcmp(ls + 0x%X, %s_K%X, %d)' % (r[0], o.prefix, r[0], 16 * len(r)) for r in runs)
    if len(roots) > 1: print('static int %s_consts(const uint8_t* ls) { return !(%s); }' % (o.prefix, same or '0'))
    for root in roots:
        f = R.F[root]; one = len(roots) == 1
        print('/* the whole of 0x%05X%s */' % (root, ': 0 = not done (the lifted code runs)' if one else ''))
        print('static __attribute__((noinline)) int %s_run%s(spu_context* ctx)\n{' % (o.prefix, '' if one else '_%X' % root))
        print('    uint8_t* const ls = ctx->ls;')
        if one:
            print('    if (ctx->gpr[1]._u32[0] & 15u || g_spu_iojrn_ever) return 0;')
            if runs: print('    if (%s) return 0;' % same)
        print('    const __m128i lr = spu_xld(ctx, 0), sp = spu_xld(ctx, 1);')
        if keep: print('    const __m128i %s;' % kept[0])
        a = ['ctx', 'ls'] + ['spu_xld(ctx, %d)' % r if f.ein[r] & ~W0 else 'ctx->gpr[%d]._u32[0]' % r for r in sorted(f.ein)]
        for r in f.xout: print('    %s o%d;' % ('__m128i' if R.X[root][r] & ~W0 else 'uint32_t', r)); a.append('&o%d' % r)
        print('    %s_%05X(%s);' % (o.prefix, root, ', '.join(a)))
        for r in f.xout: print('    spu_xst(ctx, %d, o%d);' % (r, r) if R.X[root][r] & ~W0 else '    ctx->gpr[%d]._u32[0] = o%d;' % (r, r))
        print('    spu_xst(ctx, 0, lr); spu_xst(ctx, 1, sp);' + ('\n    ' if o.test_putback else ' ') * bool(keep) + kept[1])
        print('    return 1;\n}')
    if o.v:
        for e in order: print('%05X in %s out %s mod %s' % (e, {r: '%X' % d for r, d in R.F[e].ein.items()}, {r: '%X' % R.X[e][r] for r in R.F[e].xout}, sorted(R.F[e].mod)), file=sys.stderr)
        print('passes', n, file=sys.stderr)


def with_inserts():
    """--insert <function>:<callee>=<C statement>: the statement on a line of its own before that function's one call of that callee
    (LD_IDX_NOTE in edge_rgn_gen.h). Its names are those of the generated code: gone or twice there is an error."""
    ins = [sys.argv[i + 1] for i, a in enumerate(sys.argv[:-1]) if a == '--insert']
    if not ins: return main()
    import contextlib, io, re
    with contextlib.redirect_stdout(io.StringIO()) as b: main()
    t = b.getvalue()
    for x in ins:
        where, text = x.split('=', 1); fn, callee = (int(q, 16) for q in where.split(':'))
        m = re.search(r'^static [^\n;]*\b%s_%05X\([^\n;]*\)\n\{\n.*?^\}' % (re.escape(sys.argv[3]), fn), t, re.M | re.S)
        call = '    %s_%05X(ctx,' % (sys.argv[3], callee)
        if not m or m[0].count(call) != 1: raise SystemExit('--insert %s: %s' % (where, 'no such function' if not m else '%d calls' % m[0].count(call)))
        new = m[0].replace(call, '    ' + text.replace(',', ', ') + '\n' + call)
        for v in set(re.findall(r'\br\d+(?:_\d+)?\b', text)):
            if not re.search(r'\b%s\b' % v, m[0]): raise SystemExit('--insert %s: no %s there' % (where, v))
        t = t[:m.start()] + new + t[m.end():]
    sys.stdout.write(t)


if __name__ == '__main__': with_inserts()
