#!/usr/bin/env python3
"""Interprocedural register liveness for the lifted PPU code: reads src/recomp-wb, writes src/recomp-ipra.

    python3 tools/ipra_patch.py --src src/recomp-wb --out src/recomp-ipra --elf EBOOT.ELF

See ipra_ir.py (statements) and ipra_solve.py (the dataflow). The control flow, the guest loads and stores that matter and every
computation stay as they are; what goes is the register file's trips through ppu_context and the guest stack that nobody looks at.
"""
import argparse, collections, os, re, struct, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ipra_ir as I, ipra_solve as S
from ipra_ir import FPR, VR, CR, CTR, LR, TOC, bits

def slot(x):
    if x < 32: return "ctx->gpr[%d]" % x
    if x < 64: return "ctx->fpr[%d]" % (x - 32)
    if x < 96: return "ctx->vr[%d]" % (x - 64)
    return {CTR: "ctx->ctr", LR: "ctx->lr"}[x]
def loc(x): return "r%d_" % x if x < 32 else "f%d_" % (x - 32) if x < 64 else "v%d_" % (x - 64) if x < 96 else {CTR: "ctr_", LR: "lr_"}[x]
def ctype(x): return "uint64_t" if x < 32 or x in (CTR, LR) else "double" if x < 64 else "ppu_v128"
def stores(m): return " ".join("%s = %s;" % (slot(x), loc(x)) for x in bits(m))
def quad(m): return "0x%Xu, 0x%Xu, 0x%Xu, %uu" % (m & 0xFFFFFFFF, m >> 32 & 0xFFFFFFFF, m >> 64 & 0xFFFFFFFF, (m >> CTR & 1) | (m >> LR & 1) << 1)
PM = S.SYNC & ~4 & ~(1 << 13)                # what the checking build may fill
def loads(m): return " ".join("%s = %s;" % (loc(x), slot(x)) for x in bits(m))

R2 = re.compile(r"\br2_\b"); CSN = re.compile(r"\b_cs_(?:v?\d+)\b"); LOCALS = re.compile(r"\b(?:cr_|xer_|_sk|_hk|_cs_v?\d+)\b")
def mayfill(f):
    """the ctx slots f may poison: those its callers know it changes. A piece also restores registers for the function it belongs to:
    their slots may still be good for that function's callers"""
    return (f.ctxmod | (0 if f.frag else f.archmod)) & PM
class Emit:
    def __init__(self, Q): self.Q = Q; self.n = collections.Counter()
    def node(self, f, i):
        """the C text of one node, or None"""
        k = f.K[i]; p = f.P[i]; Q = self.Q; pre = f.pre.get(i, 0); post = f.post.get(i, 0)
        if k in ("entry", "reload", "flush"): return None
        if k == "op":
            if Q.isdead(f, i):
                y = p[6]
                if i in f.cand and y[0] == "st" and f.LA[i][0] >> y[1] & 1:        # (the address is still worked out)
                    self.used |= 1 << y[1]; self.n["slots poisoned"] += 1; return "PI_SLOT(%s + %d, %d);" % (loc(y[1]), y[2], y[4])
                if i in f.cand: self.n["slots not poisoned"] += 1
                return None
            t = p[1]
            if (f.name, i) in Q.walk:              # nobody writes a back chain any more: the walk ends where it leaves its own frame
                self.used |= f.W[i] & S.SYNC; self.n["walks over the callers' frames cut"] += 1; return "%s = 0;   /* no back chain in recomp-ipra */" % loc(p[6][1])
            if "r2_" in t and R2.search(t):
                if f.W[i] >> 2 & 1 or (f.name, i) in Q.r2odd: raise I.Odd("r2 is not the TOC in %s: %s" % (f.name, t))
                t = R2.sub("0x%08XULL" % TOC, t)
            if "ctx->lr" in t: t = t.replace("ctx->lr", "lr_")
            self.used |= (f.R[i] | f.W[i] | f.MW[i]) & S.SYNC & ~4; return t
        if k == "setlr":
            if Q.isdead(f, i): return None
            self.used |= 1 << LR; return "lr_ = %sULL;" % p
        self.used |= pre | post
        a = stores(pre); b = loads(post)
        if k == "ret": return (a + " PI_OUT(%s); return;" % quad(mayfill(f) & ~f.hrl)).strip()
        if k == "tret": return "return;"
        if k == "trap": return "__builtin_trap();"
        if k == "goto": return "goto %s;" % p
        t = {"call": "%s(ctx);", "tail": "PPU_TAIL(%s);", "hle": "ps3_hle_call(%su, ctx);"}[k] % (p if k != "hle" else p[0]) if k in ("call", "tail", "hle") else "ps3_indirect_call(ctx);" if k == "icall" else "lv2_syscall(ctx);" if k == "sys" else p[1]
        if i in f.stop and k != "tail": b = "return;"
        elif k == "tail": g = Q.P[p]; t = "PI_OUT(%s); %s" % (quad(mayfill(f) & ~(g.hin | g.sin | g.hrl | f.hrl)), t)
        elif k == "icall": t += " PI_OUT(%s);" % quad(PM & ~(Q.irl | 2))
        return " ".join(x for x in (a, t, b) if x)
    def walk(self, f, items, out, ind):
        """items as lines; returns whether control can run off the end"""
        pad = "    " * ind; run = True
        for it in items:
            k, i = it[0], it[1]
            if i not in f.LA:
                run = False
                if k in ("if", "gate"):            # a label inside may still be reached
                    self.walk(f, it[2], out, ind); self.walk(f, it[3], out, ind)
                elif k == "switch":
                    for c, b in it[2]: self.walk(f, b, out, ind)
                continue
            if k == "n":
                t = self.node(f, i)
                if t is not None:
                    for x in LOCALS.findall(t): self.loc.add(x)
                    out.append(pad + t)
                run = f.K[i] not in ("ret", "tret", "trap", "goto", "tail") and i not in f.stop
            elif k == "lab": out.append("%s: ;" % f.P[i]); run = True
            elif k == "gate":
                ta = it[2]; j = ta[0][1]
                if f.pre.get(j): raise I.Odd("a gate after the first store in " + f.name)
                out.append(pad + "if (%s) { %s(ctx); return; }" % (f.P[i], f.P[j])); self.gate = len(out)
                if it[3]: raise I.Odd("gate else")
            elif k == "if":
                c = f.P[i]
                self.used |= (f.R[i] | f.W[i]) & S.SYNC & ~4
                if "r2_" in c: c = R2.sub("0x%08XULL" % TOC, c)
                for x in LOCALS.findall(c): self.loc.add(x)
                a, b = [], []; ra = self.walk(f, it[2], a, ind + 1); rb = self.walk(f, it[3], b, ind + 1) if it[3] else True
                if not a and not b: out.append(pad + "(void)(%s);" % c) if f.W[i] else None
                elif len(a) == 1 and not b and ":" not in a[0]: out.append(pad + "if (%s) { %s }" % (c, a[0].strip()))
                else:
                    out.append(pad + "if (%s) {" % c); out += a
                    if b: out.append(pad + "} else {"); out += b
                    out.append(pad + "}")
                run = ra or rb
            elif k == "switch":
                self.used |= 1 << CTR; out.append(pad + "switch ((uint32_t)ctr_) {")
                for c, b in it[2]:
                    if c is None: out.append(pad + "default: __builtin_trap();"); continue
                    o = []; r = self.walk(f, b, o, ind + 1)
                    if r: raise I.Odd("a switch case that falls through in " + f.name)
                    out.append(pad + "case %su:" % c); out += o
                out.append(pad + "}"); run = True      # (whatever follows is reached by a label only)
        return run
    def body(self, f):
        self.used = 0; self.loc = set(); self.gate = 0; out = []
        self.walk(f, f.tree, out, 1)
        d = []; e0 = f.hin | f.sin
        for x in bits(self.used & S.SYNC & ~4): d.append("%s %s = %s;" % (ctype(x), loc(x), slot(x) if e0 >> x & 1 else "{}" if 64 <= x < 96 else "0"))
        for x in sorted(self.loc): d.append({"cr_": "uint32_t cr_ = 0;", "xer_": "uint32_t xer_ = 0;", "_sk": "int _sk = 0;", "_hk": "int _hk = 0;"}.get(x) or ("ppu_v128 %s = {};" if x.startswith("_cs_v") else "double %s = 0;" if x in f.csd else "uint64_t %s = 0;") % x)
        lines = []; cur = "   "
        for x in d:
            if len(cur) + len(x) > 180: lines.append(cur); cur = "   "
            cur += " " + x
        if cur.strip(): lines.append(cur)
        if self.gate > 1: raise I.Odd("a gate that is not the first statement of " + f.name)
        lines.append("    PI_IN(%s);" % quad(mayfill(f) & ~e0))
        return out[:self.gate] + lines + out[self.gate:]

HEADER = "/* tools/ipra_patch.py: made from recomp-wb; registers cross a call in ctx only when the other side reads them */\n"
def write(Q, src, out, only=None, log=print):
    P = Q.P; os.makedirs(out, exist_ok=True); byfile = collections.defaultdict(list); E = Emit(Q)
    for f in P.values(): byfile[f.file].append(f)
    for name in sorted(os.listdir(src)):
        if only and name not in only: continue
        p = os.path.join(src, name)
        if not os.path.isfile(p): continue
        if name not in byfile:
            open(os.path.join(out, name), "wb").write(open(p, "rb").read()); continue
        L = open(p, encoding="utf-8", newline="").read().split("\n"); o = [HEADER.rstrip("\n")]; at = 0
        for f in sorted(byfile[name], key=lambda f: f.at):
            a, b = f.at; o += L[at:a + 1]
            if f.name in Q.reach: o += E.body(f)
            else: o.append("    __builtin_trap();   /* named by nothing */")
            at = b
        o += L[at:]
        t = "\n".join(o)
        if name == "ppu_native.cpp" and "ppu_vmx_native.h" not in t: t = t.replace('#include "ppu_vmx.h"', '#include "ppu_vmx.h"\n#include "ppu_vmx_native.h"', 1)
        t = re.sub(r'^(extern "C" uint8_t\* PPU_LEAN_CONST vm_base;\n)', r'\1#include "ppu_ipra.h"\n', t, count=1, flags=re.M)
        if '"ppu_ipra.h"' not in t: raise I.Odd("no place for ppu_ipra.h in " + name)
        open(os.path.join(out, name), "w", encoding="utf-8", newline="").write(t)
    open(os.path.join(out, "ppu_ipra.h"), "wb").write(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "ppu_ipra.h"), "rb").read())
    for k, v in sorted(E.n.items()): log("  %s: %d" % (k, v))

def elf_words(path):
    b = open(path, "rb").read()
    if b[:4] != b"\x7fELF" or b[4] != 2 or b[5] != 2: raise SystemExit("%s: not a decrypted PS3 ELF" % path)
    ph, = struct.unpack(">Q", b[0x20:0x28]); es, en = struct.unpack(">HH", b[0x36:0x3A]); W = {}
    for i in range(en):
        t, fl, off, va, pa, fs = struct.unpack(">IIQQQQ", b[ph + i * es:ph + i * es + 40])
        if t == 1 and fs:
            for k, w in enumerate(struct.unpack(">%dI" % (fs // 4), b[off:off + fs // 4 * 4])): W[va + 4 * k] = w
    return struct.unpack(">Q", b[0x18:0x20])[0], W
def taken(P, W, entry, log):
    """every function with a descriptor (code, TOC) in the image counts as one whose address is taken"""
    opd = {a: w for a, w in W.items() if W.get(a + 4) == TOC}; codes = set(opd.values()); have = {int(n[5:], 16) for n in P if n.startswith("func_")}
    if codes - have: raise SystemExit("descriptors of functions that were not lifted: " + " ".join("%08X" % x for x in sorted(codes - have)[:20]))
    if entry not in opd: raise SystemExit("the ELF's entry is no descriptor")
    log("  %d descriptors, %d functions with one, %d without" % (len(opd), len(codes), len(have) - len(codes)))
    return {"func_%08X" % c for c in codes} | S.HOST_CALLED
def tables(P, W, log):
    """every `switch ((uint32_t)ctx->ctr)` has a jump table in the image with the same targets: its default cannot be reached"""
    n = 0
    want = {}
    for f in P.values():
        for i, k in enumerate(f.K):
            if k == "switch": want[(f.name, i)] = None
    def cases(items, i):
        for it in items:
            if it[0] == "switch" and it[1] == i: return {int(c, 16) for c, b in it[2] if c}
            for sub in (it[2:] if it[0] in ("if", "gate") else [b for c, b in it[2]] if it[0] == "switch" else ()):
                r = cases(sub, i)
                if r is not None: return r
    for n, i in want: want[(n, i)] = cases(P[n].tree, i)
    left = dict(want); every = set().union(*want.values()) if want else set(); ks = sorted(W)
    for rel in (True, False):
        run = []; prev = None
        for a in ks + [None]:
            if a is not None and prev is not None and a == prev + 4 and run and ((W[a] + (run[0] if rel else 0)) & 0xFFFFFFFF) in every: run.append(a)
            else:
                run = [a] if a is not None and ((W[a] + (a if rel else 0)) & 0xFFFFFFFF) in every else []
            if run:
                s = {(W[x] + (run[0] if rel else 0)) & 0xFFFFFFFF for x in run}
                for k in [k for k, c in left.items() if c == s]: del left[k]
            prev = a
    # a table may start inside another one's run: search again from every address for what is left
    for k in list(left):
        c = left[k]
        for a in ks:
            for rel in (True, False):
                f = (lambda x: (W[x] + a) & 0xFFFFFFFF) if rel else (lambda x: W[x])
                if f(a) not in c: continue
                x = a; s = set()
                while x in W and f(x) in c: s.add(f(x)); x += 4
                if s == c: left.pop(k, None); break
            if k not in left: break
    if left: raise SystemExit("no jump table found for the switch in " + " ".join(k[0] for k in left))
    log("  %d switches over ctr, each with its table in the image" % len(want))

def solve(src, elf, log=print):
    t0 = time.time(); P = S.load(src); log("  %d functions read, %.0f s" % (len(P), time.time() - t0))
    entry, W = elf_words(elf); tk = taken(P, W, entry, log); tables(P, W, log)
    Q = S.Program(P, tk, log); Q.walkers(); Q.summaries()
    odd = [f.name for f in P.values() if f.taken and f.archmod & (S.NV | 1 << LR) & ~4]
    if odd: raise SystemExit("address-taken functions that change a call-preserved register: " + " ".join(odd))
    Q.passed(); Q.liveness(); Q.place(); return Q
def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--src", required=True); ap.add_argument("--out", required=True); ap.add_argument("--elf", required=True, help="the decrypted EBOOT.ELF recomp-wb was lifted from")
    ap.add_argument("--quiet", action="store_true"); ap.add_argument("--contracts", help="also save the solved program (a pickle) for ipra_test/ipra_test.py")
    a = ap.parse_args(); log = (lambda *x: None) if a.quiet else print
    Q = solve(a.src, a.elf, log)
    if a.contracts:
        import pickle
        Q.log = None; pickle.dump(Q, open(a.contracts, "wb"), protocol=5); Q.log = log
    write(Q, a.src, a.out, log=log); print("written " + a.out)
if __name__ == "__main__": main()
