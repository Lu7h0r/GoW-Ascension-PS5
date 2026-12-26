"""Condition flags as plain locals in the lifted PPU code (v00.95; run after a relift, idempotent).

usage: python3 tools/deadflags_patch.py <in dir: src/recomp-wb> <out dir>

The lift keeps the guest's CR and XER in ctx: every function stored its cr_ / xer_ before each call and return and read
them again after, so each compare had to make the whole CR field (~8 instructions) and each addic/subfc its carry, though
nothing ever read them. The PPC64 ABI makes cr0, cr1, cr5-7 and XER volatile, and this script does not take the ABI's word
for it: it solves the liveness of those bits over every lifted function (jump tables, tail calls and calls included) and
leaves alone every function that gets a flag from its caller, hands one to a callee, or takes one from a call's return.
Everywhere else cr_ and xer_ become locals that never touch ctx; a function that uses cr2-cr4 keeps those in ctx->cr. The
summary-overflow bit is never set by any lifted instruction (checked), so its copies into CR go too.
"""
import collections, glob, os, re, sys
from concurrent.futures import ProcessPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from flags_liveness import HEAD, one, solve, VOL, CA, flags
MARK = "/* tools/deadflags_patch.py */\n"
NONVOL = 0x00FFF000

def rewrite(args):
    src, dst, keep = args
    out = []; fn = None; body = []; n = [0, 0, 0]
    def flush():
        if fn in keep:
            n[2] += 1; return body
        nv = False
        for l in body:
            R, W, _ = flags(l)
            if (R | W) & NONVOL: nv = True
        r = []
        for l in body:
            if "xer" in l:
                l = l.replace("uint32_t xer_ = ctx->xer;", "uint32_t xer_ = 0;").replace("ctx->xer = xer_; ", "").replace("ctx->xer = xer_;", "").replace("xer_ = ctx->xer; ", "").replace("xer_ = ctx->xer;", "")
                l = l.replace(" | ((xer_ >> 31) & 1u)", "").replace(" _c |= (uint32_t)((xer_ >> 31) & 1u);", "").replace(" | ((xer_ >> 31) << 28)", "")
                assert "xer_ >> 31" not in l, l
            if "ctx->cr" in l:
                if nv: l = l.replace("ctx->cr = cr_;", "ctx->cr = cr_ & 0x00FFF000u;")
                else: l = l.replace("uint32_t cr_ = ctx->cr;", "uint32_t cr_ = 0;").replace("ctx->cr = cr_; ", "").replace("ctx->cr = cr_;", "").replace("cr_ = ctx->cr; ", "").replace("cr_ = ctx->cr;", "")
            if l.strip(): r.append(l)
        n[1 if nv else 0] += 1
        return r
    for l in open(src, encoding="latin-1", newline=""):
        if l == MARK: sys.exit(src + ": already patched")
        m = HEAD.match(l)
        if m: fn = m.group(1); body = []; out.append(l); continue
        if fn:
            if l.startswith("}"): out += flush(); out.append(l); fn = None
            else: body.append(l)
        else: out.append(l)
    k = next(i for i, l in enumerate(out) if l.startswith('#include "ppu_recomp.h"')) + 1
    out.insert(k, MARK)
    with open(dst + ".tmp", "w", encoding="latin-1", newline="") as f: f.write("".join(out))
    os.replace(dst + ".tmp", dst)
    return n

def main():
    src, dst = sys.argv[1:3]
    files = sorted(glob.glob(src + "/ppu_recomp_*.cpp")) + glob.glob(src + "/ppu_native.cpp"); P = {}
    with ProcessPoolExecutor(12) as ex:
        for r in ex.map(one, files): P.update(r)
        for fn, (f, nodes, odd) in P.items():
            for o in odd:
                if o.startswith("call? ") or o.startswith("switch "): continue
                sys.exit("%s: a flag statement this script does not know: %s" % (fn, o[:200]))
        LI = {}
        while True:
            ch = 0
            for fn, (f, nodes, o) in P.items():
                v = solve(nodes, LI) & VOL
                if v != LI.get(fn, 0): LI[fn] = v; ch += 1
            if not ch: break
        keep = {fn for fn, v in LI.items() if v}; why = collections.Counter({"flag from the caller": len(keep)})
        ret = set()
        for fn, (f, nodes, odd) in P.items():
            a = []; solve(nodes, LI, a)
            for c, bits, i in a:
                keep.add(fn); why["flag after a call"] += 1
                # after an indirect call (func_0049B21C, the C library's printf): a path the guest cannot take, since the
                # callee may have changed the flag; the function keeps its flags in ctx, so it reads what it stored
                if not isinstance(c, str): ret |= set(c)
            if any(o.startswith("switch ") for o in odd): keep.add(fn); why["jump table"] += 1
            if any(LI.get(t, 0) for x in nodes for t in x[3] + x[6]): keep.add(fn); why["flag for a callee"] += 1
        # a callee whose return hands a flag back: it, what it calls and where it ends up
        todo = list(ret)
        while todo:
            g = todo.pop()
            if g in keep and g in why: continue
            keep.add(g); why[g] = 1
            for x in P.get(g, (0, (), 0))[1]: todo += [t for t in x[3] + x[6] if t not in why]
        os.makedirs(dst, exist_ok=True)
        tot = [0, 0, 0]
        for n in ex.map(rewrite, [(f, os.path.join(dst, os.path.basename(f)), keep) for f in files]): tot = [a + b for a, b in zip(tot, n)]
    print("%d functions: %d without CR/XER in ctx, %d with cr2-cr4 only, %d as they were (%s)" % (sum(tot), tot[0], tot[1], tot[2],
          ", ".join("%s %d" % (k, v) for k, v in why.most_common(8))))

if __name__ == "__main__": main()
