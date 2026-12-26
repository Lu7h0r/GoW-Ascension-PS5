"""Whole-program register dataflow over the lifted PPU code. Used by ipra_patch.py."""
import collections, gc, glob, heapq, os, re, time
gc.disable()                                            # millions of small tuples and no cycles worth collecting
import ipra_ir as I
from ipra_ir import GPR, FPR, VR, CR, CTR, LR, SK, HK, CS, SREGS, TOC, bits, name

def m(*r): return sum(1 << x for x in r)
def rng(a, b): return sum(1 << x for x in range(a, b + 1))
SYNC = SREGS | 1 << CTR | 1 << LR                       # everything with a home in ctx that this tool manages
NV = m(1, 2, 13) | rng(14, 31) | rng(FPR + 14, FPR + 31) | rng(VR + 20, VR + 31)      # the ABI's call-preserved registers
ARG = rng(3, 10) | rng(FPR + 1, FPR + 13) | rng(VR + 2, VR + 13)                      # the ABI's argument registers
RET = m(3, FPR + 1, VR + 2)                                                           # what may come back in ...
RETI = RET | m(4)                                                                     # ... (r4: read after some calls; f2-f4, v3: never)
CRM = ((1 << 34) - 1) << CR
LOCAL = ~SYNC                                           # cr, xer, _cs_, _sk, _hk: locals no call touches

HLE_IN, HLE_MOD, HLE_STW = m(1, LR) | rng(3, 10), m(3), frozenset([(0x28, 8)])
SYS_IN, SYS_MOD = m(1, 11, 13, LR) | rng(3, 10), rng(3, 7)
NORET_HLE = {0xE6F2C1E7, 0xAFF080A4}      # sys_process_exit, sys_ppu_thread_exit: the host ends the process, or unwinds to the thread's start
NORET_SYS = {22, 41}                      # the same two as system calls
HOOKS = {   # name: (reads, may change, slots it may overwrite)
    "ppu_vram_guard": (m(3, 4, 5, LR), 0, 0), "ppu_vram_trap": (m(3, 4, 5, LR), 0, 0), "ppu_vram_shrink_check": (m(1, 3, 4, 5, LR), 0, SYNC & ~m(1, 2, 3, 4, 5, 13, LR, CTR)),
    "ppu_vram_desc_check": (m(4), 0, 0), "ppu_zprepass_skip": (m(3), m(3), 0), "ppu_texstream_budget": (m(29), 0, 0), "ppu_game_log": (m(1, 4), 0, 0)}

CSF = re.compile(r"(_cs_\d+) = f\d+_;|f\d+_ = (_cs_\d+);")

def args(p):
    """the argument registers of p that can belong to one argument list"""
    nf = 0
    while p >> (FPR + 1 + nf) & 1 and nf < 13: nf += 1
    nv = 0
    while p >> (VR + 2 + nv) & 1 and nv < 12: nv += 1
    p &= ~(rng(FPR + 1 + nf, FPR + 14) | rng(VR + 2 + nv, VR + 14))
    holes = nf + 3 * nv                          # a float takes one word of the list, a vector two and maybe one to align
    for x in range(3, 11):
        if p >> x & 1: continue
        holes -= 1
        if holes < 0: return p & ~rng(x, 10)
    return p

class Fn:
    __slots__ = ("name", "kind", "file", "at", "decl", "tree", "K", "P", "R", "W", "MW", "pure", "succ", "preds", "order", "blocks", "bsucc", "bpred", "calls", "tails", "labs",
                 "out", "slots_out", "stw", "helpw", "top", "addr", "deep", "tailr1", "tailval", "sv", "pre", "post", "V0",  "stop", "live", "csd", "pe", "pd", "poss", "home", "orig", "reads", "LB", "sym", "res", "hin", "sin", "hrl", "frag", "taken", "archmod", "ctxmod", "keep", "dead", "V", "G", "S", "RE", "LA", "readslots", "tv", "cand", "nor1", "Lh", "Ls", "bad")

def build(fn, stmts):
    """nodes with explicit successors, and the tree the output is printed from"""
    K, P, R, W, MW, pure, succ = [], [], [], [], [], [], []
    labs = {}; gotos = []; pend = []; calls = set(); tails = set()
    def node(k, p, r=0, w=0, mw=0, pu=False):
        i = len(K); K.append(k); P.append(p); R.append(r); W.append(w); MW.append(mw); pure.append(pu); succ.append([])
        if k in ("op", "if"): R[i] &= ~4               # r2 is one value everywhere: a constant in the new text
        for a in pend: succ[a].append(i)
        pend.clear(); pend.append(i); return i
    def walk(ss):
        tree = []; trap = False
        for s in ss:
            k = s[0]
            if trap and k in ("ret", "tail"): i = node("tret", None); tree.append(("n", i)); pend.clear(); trap = False; continue     # a guest assertion: never comes back
            trap = trap and k in ("flush", "op")
            if k == "op": tree.append(("n", node("op", s, s[2], s[3], s[4], s[5])))
            elif k in ("reload", "flush"): tree.append(("n", node(k, s[1])))
            elif k == "setlr": tree.append(("n", node("setlr", s[1], 0, 1 << LR, 1 << LR, True)))
            elif k == "decl": continue
            elif k == "trapmark": trap = True; continue
            elif k == "call": tree.append(("n", node("call", s[1]))); calls.add(s[1])
            elif k in ("icall", "sys", "hle", "hook"): tree.append(("n", node(k, s[1:] if k != "hook" else s[1:], 0, 1 << HK if k == "hook" else 0, 1 << HK if k == "hook" else 0)))
            elif k == "tail": i = node("tail", s[1]); tree.append(("n", i)); tails.add(s[1]); pend.clear()
            elif k == "ret": i = node("ret", None); tree.append(("n", i)); pend.clear()
            elif k == "goto": i = node("goto", s[1]); gotos.append(i); tree.append(("n", i)); pend.clear()
            elif k == "lab": i = node("lab", s[1]); labs[s[1]] = i; tree.append(("lab", i))
            elif k in ("if", "gate"):
                i = node("if", s[1], s[2] if k == "if" else 0, s[3] if k == "if" else 0, s[3] if k == "if" else 0)
                a, b = (s[4], s[5]) if k == "if" else (s[2], ())
                if k == "gate":
                    if len(a) != 2 or a[0][0] != "call" or a[1][0] != "ret": raise I.Odd("gate")
                    a = (("tail", a[0][1]),)       # the ppn_ copy returns to this function's caller
                ta = walk(a); pa = list(pend); pend.clear(); pend.append(i)
                tb = walk(b); pend.extend(x for x in pa if x not in pend)
                tree.append((k, i, ta, tb))
            elif k == "switch":
                i = node("switch", None, 1 << CTR); cs = []; ends = []
                for c, body in s[1]:
                    pend.clear(); pend.append(i)
                    if c is None:                  # `default: ps3_indirect_call(ctx); return;`: no table has such an entry (ipra_patch.py proves it)
                        if [x[0] for x in body] != ["icall", "ret"]: raise I.Odd("switch default")
                        cs.append((None, [("n", node("trap", None))])); pend.clear(); continue
                    cs.append((c, walk(body))); ends += pend
                pend.clear(); pend.extend(ends); tree.append(("switch", i, cs))
            else: raise I.Odd(str(s))
        return tree
    node("entry", None)
    fn.tree = walk(stmts)
    if pend: i = node("ret", "end"); fn.tree.append(("n", i)); pend.clear()
    for i in gotos: succ[i].append(labs[P[i]])
    fn.K, fn.P, fn.R, fn.W, fn.MW, fn.pure, fn.succ, fn.labs = K, P, R, W, MW, pure, succ, labs
    fn.calls, fn.tails = calls, tails
    fn.csd = {a or b for p in P if type(p) is tuple and p and p[0] == "op" and "_cs_" in p[1] for a, b in CSF.findall(p[1])}
    link(fn)
def link(fn):
    K, succ = fn.K, fn.succ
    seen = [False] * len(K); order = []; st = [(0, iter(succ[0]))]; seen[0] = True      # reverse postorder
    while st:
        i, it = st[-1]
        for j in it:
            if not seen[j]: seen[j] = True; st.append((j, iter(succ[j]))); break
        else: order.append(i); st.pop()
    order.reverse(); fn.order = order
    preds = [[] for _ in K]
    for i in order:
        for j in succ[i]: preds[j].append(i)
    # straight runs of nodes
    fn.preds = preds; at = {}; B = []
    for i in order:
        if i == 0 or len(preds[i]) != 1 or len(succ[preds[i][0]]) != 1: at[i] = len(B); B.append([i])
    for b in B:
        i = b[0]
        while len(succ[i]) == 1 and succ[i][0] not in at: i = succ[i][0]; b.append(i)
    fn.blocks = B; fn.bsucc = [[at[j] for j in succ[b[-1]]] for b in B]; fn.bpred = [[] for _ in B]
    for x, ss in enumerate(fn.bsucc):
        for y in ss: fn.bpred[y].append(x)

def glue(P, f):
    """a function and the pieces it jumps into as one graph"""
    mem = [f]; base = {}; n = 0
    for x in mem:
        base[x.name] = n; n += len(x.K); mem += [P[t] for t in sorted(x.tails) if P[t].frag and P[t] not in mem]
    g = Fn(); g.name = f.name; g.frag = False; g.K, g.P, g.MW, g.succ = [], [], [], []
    for x in mem:
        b = base[x.name]
        for i, k in enumerate(x.K):
            t = k == "tail" and x.P[i] in base and P[x.P[i]].frag
            g.K.append("goto" if t else k); g.P.append(x.P[i]); g.MW.append(x.MW[i]); g.succ.append([base[x.P[i]]] if t else [b + j for j in x.succ[i]])
    link(g); return g, mem

def load(src, files=None):
    P = {}; T = []
    for p in sorted(glob.glob(os.path.join(src, "ppu_recomp_*.cpp"))) + [os.path.join(src, "ppu_native.cpp")]:
        f = os.path.basename(p); cur = None; body = []
        for n, l in enumerate(open(p, encoding="utf-8", newline="")):
            if cur is None:
                h = I.HEAD.match(l)
                if h: cur = h[1]; start = n; body = []
                elif 'static const' in l or T: pass
                continue
            if l[:1] == "}":
                fn = Fn(); fn.name = cur; fn.file = f; fn.at = (start, n); fn.kind = cur[:4].rstrip("_")
                build(fn, I.lines(body)); P[cur] = fn; cur = None; continue
            body.append(l)
    return P

# ---- symbolic values: None = unknown, ("E", X, off) = entry value of register X plus a constant, ("K", c), ("D", node, off) = a frame made
#      with an unknown size, ("M", Y, off, size) = what the caller's memory held at entry at (entry value of Y) + off
E0 = [("E", x, 0) for x in range(I.NVAR)]
RZ = I.RZ                                                # (forward only) unknown once a call may have written below r1
BC = I.BC                                                # (forward only) what the word r1 points at holds: the back chain
THRU = NV | 1 << LR                                      # entry values that may be followed through a stack slot
def addv(v, c):
    if v is None or v[0] == "M": return None
    if v[0] == "K": return ("K", v[1] + c)
    return (v[0], v[1], v[2] + c)
def kill(sl, b, o, n):
    """a store of n bytes at (base b, offset o): forget the slots it touches"""
    for k in [k for k in sl if k[0] == b and k[1] < o + n and k[1] + sl[k][1] > o]: del sl[k]
    sl[(b, o)] = (None, n)
def lookup(sl, b, o, n, rz=False):
    x = sl.get((b, o))
    if x: return x[0] if x[1] == n else None
    for k, (v, z) in sl.items():
        if k[0] == b and k[1] < o + n and k[1] + z > o: return None
    if b[0] == "E" and (o >= 0 or b[1] != 1 or (rz and o >= -288)): return ("M", b[1], o, n)
    return None
def res(v, off, n):
    """(base, offset) of an address, or None"""
    v = addv(v, off)
    if v is None or v[0] == "K": return None
    o = v[2]
    if n == 16: o &= ~15
    return ((v[0], v[1]), o)

EXACT = True         # what a direct callee certainly reads is live before the call, argument or not: a value the guest's program never set stays the one it was
HARDIN = NV | 1 << LR | 1 << CTR | 1 << 1 | 1 << 13        # live into a direct callee whatever happened before
UNSET = {"func_005F31F0": m(17, 18), "func_002B5DE8": m(FPR + 27)}      # variables the guest's compiler saw no value for on the first pass of a loop
HOST_CALLED = {"func_0036F2D0"}           # by ascension_vram_guard.cpp, in a loop on its caller's ctx: the same contract as an indirect call
WALKERS = {"func_004F6B5C",               # the C library's allocation trace: notes the return addresses of its callers. On only when 0x00A02068 and
#                                           0x00A0206C hold something: bss, handed to func_004F68BC by the start-up code and written by nobody
           "func_004FA08C"}               # the C library's abort(): writes the return addresses to the tty (its own caller's stays right), then ends
R13_OK = {"func_000F0FA8"}                # a table between two functions, lifted as if it were code (lmw r10,-0x7392(r12))
INDHARD = m(1, 13) | 1 << LR | 1 << CTR                    # what an indirect callee may take besides the argument registers
class Program:
    def __init__(self, P, taken, log=print):
        self.P = P; self.taken = taken; self.log = log
        self.callers = collections.defaultdict(set)
        for f in P.values():
            f.taken = f.name in taken; f.top = True; f.out = None; f.slots_out = None; f.stw = frozenset(); f.helpw = {}; f.addr = {}
            f.hin = f.sin = f.hrl = 0; f.archmod = 0; f.ctxmod = 0; f.keep = set(); f.bad = 0
            for g in f.calls | f.tails: self.callers[g].add(f.name)
        called = set().union(*(f.calls for f in P.values())); tailed = set().union(*(f.tails for f in P.values()))
        for f in P.values(): f.frag = f.name in tailed and f.name not in called and not f.taken
        for f in P.values():                                 # a ppn_ copy is what its func_ is
            if f.kind == "ppn": f.frag = f.frag and P["func_" + f.name[4:]].frag
        self.reach = set(); st = [x for x in taken if x in P]
        while st:
            x = st.pop()
            if x in self.reach: continue
            self.reach.add(x); st += P[x].calls | P[x].tails
        self.indmod = SYNC & ~NV & ~(1 << LR); self.indstw = frozenset((x, 8) for x in (8, 0x10, 0x28, 0x30, 0x38, 0x40, 0x48, 0x50, 0x58, 0x60, 0x68))

    # ---- 1. forward: what every function does to every register, as a symbolic value
    def subst(self, v, val, sl):
        if v is None: return None
        if v[0] == "E": return addv(val[v[1]], v[2]) if v[2] else val[v[1]]
        if v[0] == "K": return v
        if v[0] == "M":
            a = res(val[v[1]], v[2], v[3])
            return lookup(sl, a[0], a[1], v[3], val[RZ] is not None) if a else None
        return None
    def clobber(self, val, sl, mod, stw, frame=True):
        """a call nothing is known about: the ABI's word, with a count of the possible targets it could not be proven for"""
        r1 = res(val[1], 0, 1)
        for x in bits(mod): val[x] = None
        if frame: val[RZ] = None; self.below(sl, r1)
        if r1:
            for o, n in stw: kill(sl, r1[0], r1[1] + o, n)
    def below(self, sl, r1):
        if r1 is None: sl.clear(); return
        for k in [k for k in sl if k[0] == r1[0] and k[1] < r1[1]]: del sl[k]
    def apply(self, g, val, sl):
        """the effect of a direct call or tail jump on the state; False when g is not known to return yet"""
        if g.top or g.out is None: return False
        new = [self.subst(v, val, sl) if v is not E0[x] else val[x] for x, v in enumerate(g.out)]
        wr = [(res(val[b], o, n), n, self.subst(v, val, sl)) for (b, o), (v, n) in g.helpw.items()]
        r1 = res(val[1], 0, 1); self.below(sl, r1)
        for a, n, v in wr:
            if a: kill(sl, a[0], a[1], n); sl[a] = (v, n)
        if r1:
            for o, n in g.stw: 
                if (1, o) not in g.helpw: kill(sl, r1[0], r1[1] + o, n)
        for x in range(CS): 
            if x < CR or x in (CTR, LR): val[x] = new[x]
        if not g.frag: val[RZ] = None
        return True
    def forward(self, f):
        K, P, MW, B, bsucc = f.K, f.P, f.MW, f.blocks, f.bsucc
        IN = [None] * len(B); IN[0] = (E0[:], {}); IN[0][0][2] = ("K", TOC); IN[0][0][BC] = ("M", 1, 0, 8)
        f.stop = set(); stw = set(); addr = {}; outs = {}; work = {0}; hq = [0]; f.tailr1 = {}
        while hq:
            b = heapq.heappop(hq)
            if b not in work: continue
            work.discard(b); nv, ns = IN[b][0][:], dict(IN[b][1]); alive = True
            for i in B[b]:
                k = K[i]
                if self.last and k in ("call", "icall", "hle", "sys", "hook"): f.tailr1[i] = res(nv[1], 0, 1)
                if k == "op":
                    if self.last and nv[2] != ("K", TOC) and (P[i][2] >> 2 & 1): self.r2odd.add((f.name, i))
                    self.op(f, i, nv, ns, addr, stw)
                elif k == "call": alive = self.apply(self.P[P[i]], nv, ns)
                elif k == "tail":
                    f.tailr1[i] = res(nv[1], 0, 1)
                    if self.last: f.tailval[i] = sum(1 << x for x in bits(THRU) if nv[x] == E0[x])
                    if self.apply(self.P[P[i]], nv, ns): outs[i] = (nv, ns)
                    else: outs.pop(i, None)
                    alive = False
                elif k == "ret": outs[i] = (nv, ns); alive = False
                elif k in ("trap", "tret"): alive = False
                elif k == "icall": self.clobber(nv, ns, self.indmod, self.indstw)
                elif k == "hle": self.clobber(nv, ns, HLE_MOD, HLE_STW); alive = int(P[i][0], 16) not in NORET_HLE
                elif k == "sys": alive = not (nv[11] and nv[11][0] == "K" and nv[11][1] in NORET_SYS); self.clobber(nv, ns, SYS_MOD, frozenset(), False)
                elif k == "hook": self.clobber(nv, ns, HOOKS[P[i][0]][1], frozenset(), False)
                elif k == "setlr": nv[LR] = ("K", int(P[i], 16))
                elif MW[i]:
                    for x in bits(MW[i] & ~CRM): nv[x] = None
                if not alive:
                    if self.last: f.stop.add(i)
                    break
            if not alive: continue
            for j in bsucc[b]:
                o = IN[j]
                if o is None: IN[j] = (nv[:], dict(ns)); ch = True
                else:
                    ch = False; v0 = o[0]
                    if len(f.bpred[j]) == 1: IN[j] = (nv[:], dict(ns)); ch = True
                    else:
                        for x in range(I.NVAR):
                            a = v0[x]
                            if a is not None and a is not nv[x] and a != nv[x]:
                                if x == 1:                 # frames of different sizes meet: one name for "the frame here"
                                    if a[1] == ("J", j): continue
                                    v0[1] = ("D", ("J", j), 0); ch = True; continue
                                v0[x] = None; ch = True
                        s0 = o[1]
                        for key in [key for key in s0 if ns.get(key) != s0[key]]:
                            a = s0[key]; c = ns.get(key); z = max(a[1], c[1]) if c else a[1]     # one side only: not the entry's memory any more
                            if a[0] is not None or a[1] != z: s0[key] = (None, z); ch = True
                        for key in ns:
                            if key not in s0: s0[key] = (None, ns[key][1]); ch = True
                if ch and j not in work: work.add(j); heapq.heappush(hq, j)
        f.addr = addr; self.outs = outs; f.live = [x for x in range(len(B)) if IN[x] is not None]
        # the join over all exits
        if not outs: return None, frozenset(stw), {}
        it = iter(outs.values()); v, s = next(it); v = v[:]; s = dict(s)
        for v2, s2 in it:
            for x in range(I.NVAR):
                if v[x] != v2[x]: v[x] = None
            for key in list(s):
                if s2.get(key) != s[key]: s[key] = (None, max(s[key][1], s2[key][1] if key in s2 else 0))
            for key in s2:
                if key not in s: s[key] = (None, s2[key][1])
        for x in range(CS, I.NVAR): v[x] = None
        hw = {}
        for (b, o), (vv, n) in s.items():
            if b[0] == "E" and (b[1] != 1 or o >= 0): hw[(b[1], o)] = (vv if vv is None or vv[0] != "D" else None, n)
        v = [None if x is not None and x[0] == "D" else x for x in v]
        for i, nd in outs.items():
            if K[i] == "tail":
                g = self.P[P[i]]; r1 = f.tailr1[i]
                for o, n in g.stw:
                    if r1 and r1[0] == ("E", 1) and r1[1] + o >= 0: stw.add((r1[1] + o, n))
        return v, frozenset(stw), hw
    def op(self, f, i, val, sl, addr, stw):
        _, t, R, W, MW, pure, sy, ac = f.P[i]
        put = None; done = False; bc = None
        if sy:
            k = sy[0]
            if k == "copy": put = (sy[1], val[sy[2]])
            elif k == "mask":                               # an address: the stack is below 4 GB, so r1 + c is itself (and the shift changes nothing)
                v = val[sy[2]]; put = (sy[1], v if v is not None and (v[0] == "D" or v[0] == "E" and v[1] == 1) else None)
            elif k == "add":
                a, b = val[sy[2]], val[sy[3]]; put = (sy[1], addv(a, b[1]) if b is not None and b[0] == "K" else addv(b, a[1]) if a is not None and a[0] == "K" else None)
            elif k == "addi": put = (sy[1], addv(val[sy[2]], sy[3]))
            elif k == "const": put = (sy[1], ("K", sy[2]))
            elif k in ("st", "stx", "stux"):
                if k == "st": a = res(val[sy[1]], sy[2], sy[4]); src, n = sy[3], sy[4]
                elif k == "stx": a = self.idx2(val, sy[1], sy[2], sy[4]); src, n = sy[3], sy[4]
                else: a = self.idx2(val, sy[1], sy[2], 8); src, n = sy[3], 8
                if k == "stux" and a is None: a = (("D", i), 0)
                if a:
                    if self.last: f.sv[i] = (val[src], res(val[1], 0, 1), src)
                    self.wr(a, n, stw); addr[i] = [(True, a[0], a[1], n)]; v = val[src]
                    kill(sl, a[0], a[1], n)
                    if v is not None and ((v[0] == "E" and v[2] == 0 and THRU >> v[1] & 1) or v[0] == "M" or v == val[1] or (v[0] == "K" and v[1] == TOC)): sl[a] = (v, n)
                else: addr.pop(i, None)
                if a and a[0][0] == "E" and k == "st" and a == res(val[1], 0, 1): val[BC] = val[src]
                if k == "stux": bc = val[src]; put = (sy[4], ("D", i, 0) if a == (("D", i), 0) else (a[0][0], a[0][1], a[1]))
                done = True
            elif k in ("ld", "ldx"):
                if k == "ld": a = res(val[sy[2]], sy[3], sy[4]); n = sy[4]
                else: a = self.idx2(val, sy[2], sy[3], sy[4]); n = sy[4]
                v = lookup(sl, a[0], a[1], n, val[RZ] is not None) if a else None
                if v is None and k == "ld" and sy[2] == 1 and sy[3] == 0 and n == 8: v = val[BC]
                if a: addr[i] = [(False, a[0], a[1], n)]
                else: addr.pop(i, None)
                put = (sy[1], v)
                done = True
            elif k == "ld4" and sy[3] & 7 == 4:              # the low half of a saved word: an address on the stack is all there (__builtin_frame_address)
                a = res(val[sy[2]], sy[3] - 4, 8); v = lookup(sl, a[0], a[1], 8, val[RZ] is not None) if a else None
                if v is None and sy[2] == 1 and sy[3] == 4: v = val[BC]
                if v is not None and (v[0] == "D" or v[0] == "E" and v[1] == 1): put = (sy[1], v)
        if not done and ac:
            l = []
            for w, b, o, n in ac:
                a = res(val[b], o, n)
                if a:
                    l.append((w, a[0], a[1], n))
                    if w: self.wr(a, n, stw); kill(sl, a[0], a[1], n)
            if l: addr[i] = l
            else: addr.pop(i, None)
        mw = MW & ~CRM
        if mw:
            for x in bits(mw): val[x] = None
            if put and W >> put[0] & 1: val[put[0]] = put[1]
            if mw >> 1 & 1:
                a = res(val[1], 0, 1); val[BC] = bc if sy and sy[0] == "stux" else lookup(sl, a[0], a[1], 8) if a else None
            if mw >> 1 & 1 and val[1] is None: val[1] = ("D", i, 0)        # a frame made larger by a computed size: still below all of ours
    def idx2(self, val, a, b, n):
        x, y = val[a], val[b]
        if y is not None and y[0] == "K": return res(x, y[1], n)
        if x is not None and x[0] == "K": return res(y, x[1], n)
        return None
    def wr(self, a, n, stw):
        if a[0] == ("E", 1) and a[1] + n > 0: stw.add((a[1], n))

    def summaries(self):
        """greatest fixed point: a function's summary starts as 'does not return' and only gets weaker"""
        self.glued = {}; self.nodrop = set()
        while True:
            self.last = False; self.fixpoint(); bad = {f.name for f in self.P.values() if f.name in self.reach and not f.frag and f.archmod & NV and f.tails}
            if bad <= set(self.glued): break
            self.log("  followed through their pieces: %s" % " ".join(sorted(bad)))
            for n in bad:
                self.glued[n], mem = glue(self.P, self.P[n]); self.nodrop |= {x.name for x in mem}
            for f in self.P.values(): f.top = True; f.out = None; f.stw = frozenset(); f.helpw = {}
        self.r2odd = set(); self.last = True                # once more over every function by itself, now that nothing changes
        for f in self.P.values(): f.sv = {}; f.tailval = {}; self.forward(f)
        self.log("  %d functions; not proven to keep every call-preserved register: %s" % (len(self.P), " ".join(sorted(bad)) or "none"))
    def fixpoint(self):
        t0 = time.time(); todo = [n for n in self.P]; rounds = 0
        while todo:
            rounds += 1; nxt = set()
            for n in todo:
                f = self.P[n]; o, stw, hw = self.forward(self.glued.get(n, f))
                if o is None: continue
                if f.top or o != f.out or stw != f.stw or hw != f.helpw:
                    f.top = False; f.out, f.stw, f.helpw = o, stw, hw
                    nxt |= self.callers[n]
            todo = sorted(nxt); self.log("  summaries: round %d, %d left, %.0f s" % (rounds, len(todo), time.time() - t0))
        for f in self.P.values():
            if f.out is None: f.archmod = 0; continue
            f.archmod = sum(1 << x for x in bits(SYNC) if f.out[x] != E0[x])
            if f.out[2] == ("K", TOC): f.archmod &= ~4

    # ---- 1a. who follows the back chain past its own frame
    def walkers(self):
        """{(function, node)}: loads of the word at +0 of a caller's frame. Per register a set of levels: 1 it may be r1 (or a copy), 2 what the
        word r1 points at held, 4 what lies beyond; flow-sensitive, and into the pieces of a function."""
        P = self.P; ent = {n: {1: 1} for n in P}; found = set(); todo = set(P)
        def join(a, b):
            ch = False
            for k, v in b.items():
                if a.get(k, 0) | v != a.get(k, 0): a[k] = a.get(k, 0) | v; ch = True
            return ch
        while todo:
            n = todo.pop(); f = P[n]; IN = {0: dict(ent[n])}; wl = [0]
            while wl:
                b = wl.pop(); s = dict(IN[b])
                for i in f.blocks[b]:
                    k = f.K[i]
                    if k == "op":
                        y = f.P[i][6]; new = None
                        if y and y[0] in ("mask", "copy") and y[1] < 32 and y[2] < 32: new = (y[1], s.get(y[2], 0))
                        elif y and y[0] in ("ld", "ld4") and y[2] < 32 and (y[3], y[4]) in ((0, 8), (4, 4)):
                            v = s.get(y[2], 0)
                            if v & ~1: found.add((n, i))
                            if y[1] < 32: new = (y[1], (v & 1) << 1 | (4 if v & ~1 else 0))
                        elif s:
                            for w, r, o, z in f.P[i][7]:
                                if not w and s.get(r, 0) & ~1 and o <= 4 and o + z > 4: found.add((n, i))
                        for x in bits(f.MW[i] & 0xFFFFFFFF): s.pop(x, None)
                        if new and new[1]: s[new[0]] = new[1]
                        s[1] = 1
                    elif k in ("call", "icall", "hle", "sys", "hook"):
                        for x in [x for x in s if x != 1 and x < 14]: del s[x]
                    elif k == "tail" and join(ent[f.P[i]], s): todo.add(f.P[i])
                for j in f.bsucc[b]:
                    if j not in IN: IN[j] = dict(s); wl.append(j)
                    elif join(IN[j], s): wl.append(j)
        w = {n for n, i in found}
        self.log("  follow the back chain past their own frame: %s" % (" ".join(sorted(w)) or "none"))
        if w - WALKERS: raise I.Odd("a stack walker nobody looked at: " + " ".join(sorted(w - WALKERS)))
        self.walk = found

    # ---- 1b. forward: which argument registers a call can be passing at all
    def passed(self):
        """For every argument register at every call: set by this function (or returned to it), the entry value, or the leftover of an
        earlier call. A leftover is no argument; a register that is a leftover on one path and the untouched entry value on the other is
        none either; and an argument list has no holes but those float and vector arguments make."""
        t0 = time.time(); P = self.P
        for f in P.values(): f.pe = f.pd = 0; f.poss = {}
        for f in P.values():
            if f.taken: f.pe = ARG
        todo = [n for n in P if n in self.reach]; k = 0
        while todo:
            nxt = set(); k += 1
            for n in todo:
                f = P[n]; self.classes(f)
                for i, p in f.poss.items():
                    if f.K[i] not in ("call", "tail"): continue
                    g = P[f.P[i]]
                    pd = p[1] if g.frag else 0; pe = p[0] & ~pd
                    if pe & ~g.pe or pd & ~g.pd: g.pe |= pe; g.pd |= pd; nxt.add(g.name)
            todo = sorted(nxt)
        self.log("  arguments: %d passes, %.0f s" % (k, time.time() - t0))
    def classes(self, f):
        K, B = f.K, f.blocks; IN = {0: (f.pe & ~f.pd, f.pd, ARG & ~f.pe & ~f.pd)}; work = [0]; f.poss = {}
        while work:
            b = work.pop(); E, D, G = IN[b]; alive = True
            for i in B[b]:
                k = K[i]
                if k in ("op", "if"):
                    w = f.MW[i] & ARG
                    if w: E &= ~w; G &= ~w; D |= w
                elif k in ("call", "icall", "hle", "sys", "hook", "tail"):
                    g = self.P[f.P[i]] if k in ("call", "tail") else None
                    p = (D | E & ~G) & ARG
                    if not (g and g.frag): p = args(p)
                    f.poss[i] = (p, D & p)
                    if k == "tail": alive = False; break
                    am = g.archmod if g else self.indmod if k == "icall" else HLE_MOD if k == "hle" else SYS_MOD if k == "sys" else HOOKS[f.P[i][0]][1]
                    am &= ARG; r = am & (RET if g or k == "icall" else ARG); E &= ~am; D = D & ~am | r; G = G & ~am | am & ~r
                if i in f.stop: alive = False; break
            if not alive: continue
            for j in f.bsucc[b]:
                o = IN.get(j); n = (E, D, G) if o is None else (o[0] | E, o[1] | D, o[2] | G)
                if n != o: IN[j] = n; work.append(j)

    # ---- 2. backward: which registers and which save slots anybody still reads
    def candidates(self):
        """stores that only save something for the caller: a call-preserved register's entry value, LR, the back chain, the TOC"""
        P = self.P
        for f in P.values(): f.orig = 0 if f.frag else THRU
        src = collections.defaultdict(list)
        for f in P.values():
            for i, v in f.tailval.items(): src[f.P[i]].append((f, v))
        for f in P.values():
            if f.frag: f.orig = THRU
        ch = True
        while ch:                                            # a piece's r31 is its function's r31 only when every way in says so
            ch = False
            for f in P.values():
                if not f.frag: continue
                o = THRU
                for g, v in src[f.name]: o &= v & g.orig
                if o != f.orig: f.orig = o; ch = True
        n = collections.Counter()
        for f in P.values():
            f.cand = {}; f.keep = set(); f.reads = frozenset(); f.hin = f.sin = f.hrl = 0; f.home = {}
            for i, (v, r1, s) in f.sv.items():
                a = f.addr.get(i)
                # a function with variable arguments stores r3-r10 to their places in its caller's frame, passed or not
                if EXACT and a and a[0][1] == ("E", 1) and v and v[0] == "E" and v[2] == 0 and 3 <= v[1] <= 10 and s == v[1] and (a[0][2], a[0][3]) == (0x30 + 8 * (s - 3), 8): f.home[i] = 1 << s
                if not a or a[0][1] != ("E", 1) or v is None: continue
                o, z = a[0][2], a[0][3]
                if v[0] == "E" and v[2] == 0 and f.orig >> v[1] & 1 and f.P[i][6][0] in ("st", "stx"):
                    x = v[1]
                    if x == 1 and not (r1 and (r1[1] == o or o == r1[1])) and f.P[i][6][2] >= 0: continue     # r1 stored anywhere but at the new frame's foot
                    f.cand[i] = (o, z)
                elif v == ("K", TOC) and s == 2 and r1 and o == r1[1] + 0x28: f.cand[i] = (o, z)
        return n

    def back(self, f):
        """one function: live registers before every node, given what its callees read and its callers want"""
        K, P, R, W, MW, pure, B = f.K, f.P, f.R, f.W, f.MW, f.pure, f.blocks
        n = len(B); LB = [(0, 0)] * n; A = {}; todo = [x for x in reversed(f.live)]; inq = set(todo); rl = {}; live = set(f.live)

        while todo:
            b = todo.pop(0); inq.discard(b); h = s = 0
            for j in f.bsucc[b]:
                if j in live: h |= LB[j][0]; s |= LB[j][1]
            nodes = B[b]; s &= ~h
            if nodes[-1] not in f.stop:
                for q, i in enumerate(nodes):
                    if i in f.stop: nodes = nodes[:q + 1]; break
            for i in reversed(nodes):
                k = K[i]; A[i] = (h, s)
                if k == "op":
                    if i in f.cand and i not in f.keep: continue
                    if pure[i] and not MW[i] & (h | s): continue
                    r = R[i]; h &= ~W[i]
                    if s & MW[i]:
                        s &= ~W[i]
                    if i in f.home: r &= ~f.home[i]; s |= f.home[i]
                    h |= r; s &= ~h
                elif k == "setlr": h &= ~(1 << LR)
                elif k == "call" or k == "tail":
                    g = self.P[P[i]]
                    if k == "tail": h, s = 0, 0; rl[i] = f.hrl
                    else:
                        if i in f.stop: h = s = 0
                        am = g.archmod; rl[i] = (h & am) | (s & am & RET); h &= ~am; s &= ~am
                    if k == "tail" and g.frag: h |= g.hin; s = (s | g.sin & (f.poss[i][0] | ~ARG)) & ~h
                    else: hi = g.hin & (-1 if EXACT else HARDIN) & ~UNSET.get(g.name, 0); h |= hi; s = (s | g.sin & (f.poss[i][0] | ~ARG) | g.hin & ~HARDIN) & ~h     # (soft: an argument is not the leftover of an earlier call)
                elif k == "ret": h, s = f.hrl, 0
                elif k in ("trap", "tret"): h = s = 0
                elif k == "icall":
                    am = self.indmod; rl[i] = (h & RETI | s & RET) & am; h = (h & ~am) | self.ihin; s = ((s & NV) | self.isin & f.poss[i][0]) & ~h
                elif k == "hle":
                    if i in f.stop: h = s = 0
                    h = (h & ~HLE_MOD) | HLE_IN & ~ARG; s = (s & ~HLE_MOD | HLE_IN & f.poss[i][0]) & ~h
                elif k == "sys":
                    if i in f.stop: h = s = 0
                    h = (h & ~SYS_MOD) | SYS_IN & ~ARG; s = (s & ~SYS_MOD | SYS_IN & ARG) & ~h      # (the kernel leaves f1 and the like alone, and inline system calls count on it)
                elif k == "hook": h |= HOOKS[P[i][0]][0]; h &= ~(1 << HK); s &= ~h
                else:
                    if W[i] or R[i]: h = h & ~W[i] | R[i]; s &= ~(W[i] | R[i])
            s &= ~h
            if (h, s) != LB[b]:
                LB[b] = (h, s)
                for j in f.bpred[b]:
                    if j in live and j not in inq: inq.add(j); todo.append(j)
        f.LB = LB; f.LA = A
        h, s = LB[0]; m2 = SYNC & ~4
        return h & m2, s & m2, rl

    def isdead(self, f, i):
        """an operation of the old text that the new one leaves out"""
        if i in f.cand and i not in f.keep: return True
        a = f.LA.get(i)
        return f.K[i] in ("op", "setlr") and f.pure[i] and a is not None and not f.MW[i] & (a[0] | a[1])

    def slots(self, f):
        """the parts of the frame somebody still reads, from this function's entry r1"""
        rd = set(); f.deep = 0                              # deep: reads from a frame of unknown depth (alloca): 1 its back chain, 2 anything else
        for i, l in f.addr.items():
            if i not in f.LA or self.isdead(f, i): continue
            for w, b, o, n in l:
                if not w and b == ("E", 1): rd.add((o, n))
                elif not w and b[0] == "D": f.deep |= 1 if 0 <= o and o + n <= 8 else 2
        for i, r1 in f.tailr1.items():
            if f.K[i] in ("call", "tail") and i in f.LA and not (r1 and r1[0] == ("E", 1)):
                for o, n in self.P[f.P[i]].reads:
                    if f.K[i] == "tail" or o + n > 0: f.deep |= 1 if 0 <= o and o + n <= 8 else 2
            elif f.K[i] in ("call", "tail") and i in f.LA:
                g = self.P[f.P[i]]
                for o, n in g.reads:
                    if f.K[i] == "tail" or o + n > 0: rd.add((o + r1[1], n))
        return frozenset(rd)

    def liveness(self):
        t0 = time.time(); P = self.P; self.note = self.candidates()
        self.ihin = 1 << CTR | m(1); self.isin = 0; self.irl = 0
        todo = [n for n in P if n in self.reach]; inq = set(todo); tk = [f for f in P.values() if f.taken]; ic = [f.name for f in P.values() if "icall" in f.K]
        hostret = m(1, 3); passes = 0; self.poskeep = set()
        for f in tk: f.hrl |= hostret
        def add(n):
            if n not in inq and n in self.reach: inq.add(n); nxt.append(n)
        while todo:
            nxt = []; passes += 1
            for n in todo:
                inq.discard(n); f = P[n]
                while True:
                    h, s, rl = self.back(f); rd = self.slots(f)
                    k = {i for i, (o, z) in f.cand.items() if i not in f.keep and (f.deep & 2 or f.deep & 1 and f.sv[i][0] == ("E", 1, 0) or any(o < q + w and q < o + z for q, w in rd) or any(o < q + 8 and q < o + z for q in self.poskeep))}
                    if not k: break
                    f.keep |= k
                for i, m1 in rl.items():
                    m1 &= SYNC & ~4
                    if f.K[i] == "icall":
                        if m1 & ~self.irl:
                            self.irl |= m1
                            for g in tk:
                                if self.irl & ~g.hrl: g.hrl |= self.irl; add(g.name)
                    else:
                        g = P[f.P[i]]
                        if m1 & ~g.hrl: g.hrl |= m1; add(g.name)
                if (h, s) != (f.hin, f.sin) or rd != f.reads:
                    f.hin, f.sin, f.reads = h, s, rd
                    for c in self.callers[n]: add(c)
                    if f.taken:
                        a, b = self.ihin | h & INDHARD, self.isin | (h | s) & ARG
                        if (a, b) != (self.ihin, self.isin):
                            self.ihin, self.isin = a, b
                            for c in ic: add(c)
            self.log("  liveness: pass %d, %d again, %.0f s" % (passes, len(nxt), time.time() - t0)); todo = nxt
        # reads outside the contract of indirect calls: registers no caller sets and results no callee gives
        self.odd_in = {f.name: f.hin & ~(ARG | INDHARD) for f in tk if f.hin & ~(ARG | INDHARD)}
        self.odd_back = {(f.name, i): h & self.indmod & ~RETI for f in P.values() if f.name in self.reach for i, (h, s) in f.LA.items() if f.K[i] == "icall" and h & self.indmod & ~RETI}
        # does any function read what a callee may have saved in its caller's frame?
        pos = collections.Counter()
        for f in P.values():
            if f.name not in self.reach: continue
            for i, r1 in f.tailr1.items():
                if f.K[i] in ("call", "icall", "hle") and i in f.LA and r1 and r1[0] == ("E", 1):
                    for o, n in f.reads:
                        if o < r1[1] + 0x70 and o + n > r1[1]: pos[o - r1[1]] += 1
        self.pos = pos

    # ---- 3. forward: which ctx slots hold the register's value, and so where a store is needed
    def ends(self, f, i):
        """(read by whoever runs next, changed by it, given back in ctx, slots it may write) of a call-like node"""
        k = f.K[i]; p = f.poss[i][0] | ~ARG
        if k in ("call", "tail"): g = self.P[f.P[i]]; return g.hin | g.sin & p, g.archmod, g.hrl, g.ctxmod
        if k == "icall": return self.ihin | self.isin & p, self.indmod, self.irl | 2, SYNC
        if k == "hle": return HLE_IN & p, HLE_MOD, HLE_MOD | 2, SYNC
        if k == "sys": return SYS_IN, SYS_MOD, SYS_MOD, SYS_MOD
        if k == "hook": h = HOOKS[f.P[i][0]]; return h[0], h[1], h[1], h[2]
        raise KeyError(k)
    def valid(self, f):
        MG = SYNC & ~4 & ~(1 << 13); K, B = f.K, f.blocks; e0 = (f.hin | f.sin) & MG
        IN = {0: (e0, MG & ~e0)}; work = [0]; f.pre = {}; f.post = {}; mod = 0
        while work:
            b = work.pop(); V, G = IN[b]; alive = True
            for i in B[b]:
                k = K[i]
                if k in ("op", "if", "setlr", "switch"):
                    w = f.W[i] & MG
                    if w and not self.isdead(f, i): V &= ~w; G &= ~w
                elif k in ("call", "icall", "hle", "sys", "hook", "tail"):
                    need, am, back, cm = self.ends(f, i); h, s = f.LA[i]
                    st = need & MG & ~V & ~G; f.pre[i] = st; mod |= st | cm; V |= st
                    if k == "tail": alive = False; break
                    f.post[i] = 0 if i in f.stop else (h | s) & am & back
                    V = V & ~cm & ~am | back & MG; G = G & ~am | am & ~back
                elif k == "ret":
                    st = f.hrl & MG & ~V & ~G; f.pre[i] = st; mod |= st; alive = False
                elif k in ("trap", "tret"): alive = False
                if i in f.stop: alive = False
                if not alive: break
            if not alive: continue
            for j in f.bsucc[b]:
                o = IN.get(j); n = (V, G) if o is None else (o[0] & V, o[1] & G)
                if n != o: IN[j] = n; work.append(j)
        f.V0 = IN
        return mod & MG
    def place(self):
        t0 = time.time(); P = self.P
        for f in P.values(): f.ctxmod = 0
        # r13 is the thread pointer: set by the host when a thread starts, never by the guest, so ctx always has it
        w = [f.name for f in P.values() if f.name in self.reach and any(f.K[i] == "op" and f.W[i] >> 13 & 1 and not self.isdead(f, i) for i in f.LA)]
        if set(w) - R13_OK: raise I.Odd("r13 is written by " + " ".join(w))
        todo = [n for n in P if n in self.reach]; passes = 0
        while todo:
            nxt = set(); passes += 1
            for n in todo:
                f = P[n]; c = self.valid(f)
                if c != f.ctxmod: f.ctxmod |= c; nxt |= self.callers[n] & self.reach
            todo = sorted(nxt)
        self.log("  stores placed: %d passes, %.0f s" % (passes, time.time() - t0))
