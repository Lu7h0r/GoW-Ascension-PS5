#!/usr/bin/env python3
"""Marked copies of the old and the new text for `ipra_harness --tree --strict`:

    python3 ipra_mark.py --contracts Q.pickle --old recomp-wb --out DIR        (writes DIR/old and DIR/new)

The new text leaves a register alone that a callee may look at although its caller never set it (the leftover of an earlier call), and
so the two texts hand over different rubbish. Here both write the same mark into such registers at the same place, before the call, the
jump or the return and after a call whose result nobody gives. The old text's saves that the new one drops go through pi_save*(): the
old run has them as long as the function runs, and when it is back its caller puts the stack's old words there again, so that both runs
find the same rubbish in a dead frame. Everything else has to be equal, store by store: a difference is a register that did not get
where it should, or a save slot that somebody reads while it counts. (That a marked register is a leftover is not shown by this test but
by the function harness, and ipra_exact.py shows that no direct call's leftover is certainly read, so that no mark hides one.)"""
import argparse, collections, os, pickle, re, sys
for d in ("..", "../tools"): sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), d))
import ipra_patch as X, ipra_solve as S
from ipra_ir import CTR, LR, SYNC

VOL = SYNC & ~S.NV & ~(1 << LR) & ~4
CALLS = ("call", "tail", "icall", "hle", "sys")
def marks(Q, f):
    """node -> (marks before it, those of them to take back after it, marks after it): valid() of the solver once more over its solution"""
    MG = SYNC & ~4 & ~(1 << 13); out = {}
    for b, (V, G) in f.V0.items():
        for i in f.blocks[b]:
            k = f.K[i]
            if k in ("op", "if", "setlr", "switch"):
                w = f.W[i] & MG
                if w and not Q.isdead(f, i): V &= ~w; G &= ~w
            elif k in CALLS or k == "hook":
                need, am, back, cm = Q.ends(f, i); h, s = f.LA[i]; V |= f.pre[i]
                if k in ("call", "tail"): g = Q.P[f.P[i]]; need = g.hin | g.sin
                elif k == "icall": need = Q.ihin | Q.isin
                elif k == "hle": need = S.HLE_IN
                live = 0 if i in f.stop else h | s; j = need & ~V & VOL
                if k == "tail": out[i] = (j & f.archmod, 0, 0); break
                out[i] = (j, j & ~am, 0 if k == "hook" else live & am & ~back & VOL)      # (what the callee leaves alone still counts for this function's callers)
                V = V & ~cm & ~am | back & MG; G = G & ~am | am & ~back
            elif k == "ret": out[i] = (f.hrl & ~(V | f.pre[i]) & VOL & f.archmod, 0, 0); break
            elif k in ("trap", "tret"): break
            if i in f.stop: break
    return out
def mark(m, back=0): return ("pi_regs _pk; pi_take(ctx, _pk, %s); " % X.quad(back) if back else "") + "PI_MARK(%s);" % X.quad(m)
def give(m): return "pi_give(ctx, _pk, %s);" % X.quad(m)
class New(X.Emit):
    def node(self, f, i):
        t = super().node(f, i); k = f.K[i]
        if t is None or k not in CALLS + ("ret",) or f.P[i] in ("end",) and "return;" not in t: return t
        if self.at is not f: self.at = f; self.mk = marks(self.Q, f)
        a, c, b = self.mk[i]
        at = t.rindex("return;") if k == "ret" else t.index({"call": "%s(ctx);" % (f.P[i],), "tail": "PPU_TAIL(", "icall": "ps3_indirect_call(", "hle": "ps3_hle_call(", "sys": "lv2_syscall("}[k])
        e = t.index(";", at) + 1
        if c: t = t[:at] + "{ " + mark(a, c) + " " + t[at:e] + " " + give(c) + " }" + t[e:]
        elif a: t = t[:at] + mark(a) + " " + t[at:]
        if b: self.used |= b; t += " " + mark(b) + " " + X.loads(b)
        return t
    at = None
TOKEN = re.compile(r"default: ?ps3_indirect_call\(ctx\); ?return;|(?:func|ppn)_[0-9A-F]{8}\(ctx\);|PPU_TAIL\(\w+\);|ps3_indirect_call\(ctx\);|lv2_syscall\(ctx\);|ps3_hle_call\([^;]*, ctx\);|\breturn;")
STORE = re.compile(r"\b(vm_(?:stk_)?write64g?|ppu_nv_stvx|vm_raw_st16)\((_sk, )?")
def saves(Q, f, t, n):
    """the stores the new text drops, under another name"""
    it = iter([(i, m[1]) for i, k in enumerate(f.K) if k == "op" for m in STORE.finditer(f.P[i][1])])
    def one(m):
        i, name = next(it); assert name == m[1], (f.name, i, name, m[1])
        if i not in f.cand or i in f.keep: return m[0]
        n["old", "save"] += 1; return "pi_save%d(" % (8 * f.P[i][6][4])
    t = STORE.sub(one, t); assert next(it, None) is None, f.name; return t
def old(Q, f, body, n):
    """the lifted text with the same marks"""
    mk = marks(Q, f); N = [i for i, k in enumerate(f.K) if k in CALLS + ("ret", "tret", "trap") and f.P[i] != "end"]; at = 0; gate = False
    def one(m):
        nonlocal at, gate
        t = m[0]
        if gate: gate = False; assert t == "return;"; return t
        i = N[at]; at += 1; k = f.K[i]; ok = {"call": "(ctx);", "tail": "PPU_TAIL(", "icall": "ps3_indirect", "hle": "ps3_hle", "sys": "lv2_", "ret": "return;", "trap": "default:", "tret": ""}[k]
        if k == "tail" and t.startswith("ppn_"): gate = True; return t
        assert ok in t and (k not in ("call", "tail") or f.P[i] in t), (f.name, k, t)
        a, c, b = mk.get(i, (0, 0, 0)); n["old", k] += bool(a or b)
        if k in ("call", "icall"): t = "const unsigned _pm = pi_n; %s pi_undo(_pm);" % t
        return "{ %s%s%s }" % (mark(a, c) + " " if a else "", t, (" " + give(c) if c else "") + (" " + mark(b) if b else "")) if a or b or k in ("call", "icall") else t
    t = TOKEN.sub(one, saves(Q, f, "\n".join(body), n)); assert at == len(N) and not gate, f.name
    for i, k in enumerate(f.K):
        if k == "ret" and f.P[i] == "end" and mk.get(i, (0, 0, 0))[0]: t += "\n    " + mark(mk[i][0])
    return t.split("\n")

HEAD = """#pragma once
#include <string.h>
static __attribute__((noinline)) void pi_mark(ppu_context* c, uint32_t g, uint32_t f, uint32_t v, uint32_t s)
{
    for (int i = 0; i < 32; i++) { const uint64_t x = 0xBAD0000000000000ull | (uint32_t)i << 8;
        if (g >> i & 1) c->gpr[i] = x;
        if (f >> i & 1) { const uint64_t y = x | 0x10000; memcpy(&c->fpr[i], &y, 8); }
        if (v >> i & 1) { const uint64_t y[2] = {x | 0x20000, x | 0x20000}; memcpy(&c->vr[i], y, 16); } }
    if (s & 1) c->ctr = 0xBAD0000000030000ull;
}
#define PI_MARK(g, f, v, s) pi_mark(ctx, g, f, v, s)
struct pi_regs { uint64_t g[32], f[32], v[32][2], ctr; };
static __attribute__((noinline)) void pi_take(ppu_context* c, pi_regs& k, uint32_t g, uint32_t f, uint32_t v, uint32_t s)
{
    for (int i = 0; i < 32; i++) { if (g >> i & 1) k.g[i] = c->gpr[i]; if (f >> i & 1) memcpy(&k.f[i], &c->fpr[i], 8); if (v >> i & 1) memcpy(k.v[i], &c->vr[i], 16); }
    if (s & 1) k.ctr = c->ctr;
}
static __attribute__((noinline)) void pi_give(ppu_context* c, pi_regs& k, uint32_t g, uint32_t f, uint32_t v, uint32_t s)
{
    for (int i = 0; i < 32; i++) { if (g >> i & 1) c->gpr[i] = k.g[i]; if (f >> i & 1) memcpy(&c->fpr[i], &k.f[i], 8); if (v >> i & 1) memcpy(&c->vr[i], k.v[i], 16); }
    if (s & 1) c->ctr = k.ctr;
}
struct pi_word { uint32_t at; uint64_t was; };
inline pi_word pi_log[1 << 20]; inline unsigned pi_n;                /* (the harness clears pi_n before a run) */
inline unsigned pi_seq, pi_from, pi_omit; inline uint32_t pi_last; inline void* pi_who;      /* (the harness leaves out saves pi_from to pi_omit to find the one that matters) */
static inline bool pi_note(uint32_t a, void* who) { const unsigned q = pi_seq++; if (q >= pi_from && q < pi_omit) { pi_last = a; pi_who = who; return false; } return true; }
static inline void pi_put(uint32_t a, const void* v) { pi_word& w = pi_log[pi_n++ & 0xFFFFF]; w.at = a; memcpy(&w.was, vm_base + a, 8); memcpy(vm_base + a, v, 8); }
static __attribute__((noinline)) void pi_save64(uint64_t a, uint64_t v) { if (!pi_note((uint32_t)a, __builtin_return_address(0))) return; v = __builtin_bswap64(v); pi_put((uint32_t)a, &v); }
static __attribute__((noinline)) void pi_save128(uint64_t a, const void* v) { a &= ~15ull; if (!pi_note((uint32_t)a, __builtin_return_address(0))) return; pi_put((uint32_t)a, v); pi_put((uint32_t)a + 8, (const uint8_t*)v + 8); }
static inline void pi_undo(unsigned n) { while (pi_n > n) { const pi_word& w = pi_log[--pi_n & 0xFFFFF]; memcpy(vm_base + w.at, &w.was, 8); } }
"""
def main():
    ap = argparse.ArgumentParser(); [ap.add_argument("--" + x, required=True) for x in ("contracts", "old", "out")]; a = ap.parse_args()
    Q = pickle.load(open(a.contracts, "rb")); Q.log = lambda *x: None; n = collections.Counter()
    X.Emit = New; X.write(Q, a.old, a.out + "/new", log=lambda *x: None); os.makedirs(a.out + "/old", exist_ok=True)
    by = collections.defaultdict(list)
    for f in Q.P.values(): by[f.file].append(f)
    for name in sorted(os.listdir(a.old)):
        p = os.path.join(a.old, name)
        if not os.path.isfile(p): continue
        t = open(p, encoding="utf-8", newline="").read()
        if name in by:
            L = t.split("\n"); o = []; at = 0
            for f in sorted(by[name], key=lambda f: f.at):
                x, y = f.at; o += L[at:x + 1]; o += old(Q, f, L[x + 1:y], n) if f.name in Q.reach else L[x + 1:y]; at = y
            t = "\n".join(o + L[at:])
        for d in ("old", "new"):
            q = os.path.join(a.out, d, name)
            if d == "new": t = open(q, encoding="utf-8", newline="").read()
            if name in by: t = re.sub(r'^(extern "C" uint8_t\* PPU_LEAN_CONST vm_base;\n)', r'\1#include "ppu_mark.h"\n', t, count=1, flags=re.M); assert "ppu_mark.h" in t, name
            open(q, "w", encoding="utf-8", newline="").write(t)
    for d in ("old", "new"): open(os.path.join(a.out, d, "ppu_mark.h"), "w").write(HEAD)
    print("marked:", " ".join("%s %d" % (k[1], v) for k, v in sorted(n.items())))
if __name__ == "__main__": main()
