#!/usr/bin/env python3
"""Builds the sources of ipra_harness.cpp: python3 ipra_test.py --contracts Q.pickle --old recomp-wb --new recomp-ipra --out DIR

Q.pickle comes from ipra_patch.py --contracts. DIR gets O_*.cpp and N_*.cpp (every function renamed O_/N_, its calls going to
stand-ins) and contracts.cpp. run.sh does all of it."""
import argparse, glob, os, pickle, re, sys
for d in ("..", "../tools"): sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), d))
import ipra_solve as S
from ipra_ir import CTR, LR

def rset(m): return "{0x%xu,0x%xu,0x%xu,%uu}" % (m & 0xFFFFFFFF, m >> 32 & 0xFFFFFFFF, m >> 64 & 0xFFFFFFFF, (m >> CTR & 1) | (m >> LR & 1) << 1)
def contracts(Q, out):
    o = ['#include "ppu_recomp.h"', "typedef void (*lf)(ppu_context*);", "struct rset { uint32_t g, f, v, s; };",
         "struct contract { uint32_t addr; uint32_t kind; uint32_t flags; lf o, n; rset hin, sin, hrl, mod, cmod; };", "struct hookc { const char* name; rset in, mod, cmod; };",
         'extern "C" void h_call(uint32_t, uint32_t, ppu_context*);']
    N = sorted(Q.P)
    for n in N: o.append("void O_%s(ppu_context*); void N_%s(ppu_context*);" % (n, n))
    for n in N: o.append("void %s(ppu_context* c) { h_call(0x%su%s, %d, c); }" % (n, "1" + n[5:] if n[0] == "p" else n[5:], " & 0x0FFFFFFFu" if n[0] == "p" else "", n[0] == "p"))
    o.append("extern const contract h_fn[] = {")
    for n in N:
        f = Q.P[n]; a = int(n.split("_")[1], 16); r = n in Q.reach
        o.append("{0x%08Xu,%d,%d,%s,%s,%s,%s,%s,%s,%s}," % (a, n[0] == "p", f.taken | f.frag << 1 | (f.out is None) << 2, "O_" + n if r else "nullptr", "N_" + n if r else "nullptr",
                 rset(f.hin & ~S.UNSET.get(n, 0)), rset(f.sin | S.UNSET.get(n, 0)), rset(f.hrl), rset(f.archmod), rset(f.ctxmod)))
    ALL = S.SYNC & ~4 & ~(1 << 13)
    o += ["};", "extern const uint32_t h_fn_count = %d;" % len(N),
          "extern const contract h_ind = {0,0,0,nullptr,nullptr,%s,%s,%s,%s,%s};" % (rset(Q.ihin), rset(Q.isin), rset(Q.irl | 2), rset(Q.indmod), rset(ALL)),
          "extern const contract h_hle = {0,0,0,nullptr,nullptr,%s,%s,%s,%s,%s};" % (rset(S.HLE_IN & ~S.ARG), rset(S.HLE_IN & S.ARG), rset(S.HLE_MOD | 2), rset(S.HLE_MOD), rset(ALL)),
          "extern const contract h_sys = {0,0,0,nullptr,nullptr,%s,%s,%s,%s,%s};" % (rset(S.SYS_IN & ~S.ARG), rset(S.SYS_IN & S.ARG), rset(S.SYS_MOD), rset(S.SYS_MOD), rset(S.SYS_MOD)),
          "extern const hookc h_hook[] = {"] + ['{"%s",%s,%s,%s},' % (n, rset(a), rset(b), rset(c or 0)) for n, (a, b, c) in sorted(S.HOOKS.items())]
    o += ["};", "extern const uint32_t h_hook_count = %d;" % len(S.HOOKS), "extern const uint32_t h_noret_hle[4] = {%s};" % ",".join("0x%Xu" % x for x in sorted(S.NORET_HLE)), "extern const uint32_t h_noret_sys[4] = {%s};" % ",".join(map(str, sorted(S.NORET_SYS)))]
    open(os.path.join(out, "contracts.cpp"), "w").write("\n".join(o) + "\n")
HEAD = re.compile(r"^void ((?:func|ppn)_[0-9A-F]{8})\(ppu_context\* ctx\) \{", re.M)
def sources(src, pre, out):
    for p in sorted(glob.glob(os.path.join(src, "ppu_*.cpp"))):
        t = open(p, encoding="utf-8", newline="").read(); names = HEAD.findall(t)
        t = HEAD.sub(lambda m: "void %s%s(ppu_context* ctx) {" % (pre, m[1]), t)
        t = re.sub(r"#define PPU_TAIL\(f\).*", "#define PPU_TAIL(f) do { f(ctx); return; } while (0)", t)
        t = re.sub(r"__atomic_load_n\(&g_ppn_on\[\d+\], __ATOMIC_RELAXED\)", "0", t)
        i = t.find("function_table[]")
        if i >= 0: t = t[:t.rindex("\n", 0, i)] + "\n"
        d = "".join("void %s%s(ppu_context* ctx);\n" % (pre, n) for n in names)
        k = HEAD.search(open(p, encoding="utf-8", newline="").read()); j = t.index("void %s%s(" % (pre, names[0])); t = t[:j] + d + t[j:]
        open(os.path.join(out, pre + os.path.basename(p)), "w", encoding="utf-8", newline="").write(t)
def main():
    ap = argparse.ArgumentParser(); ap.add_argument("--contracts"); ap.add_argument("--old"); ap.add_argument("--new"); ap.add_argument("--out", required=True); a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    if a.contracts: contracts(pickle.load(open(a.contracts, "rb")), a.out)
    if a.old: sources(a.old, "O_", a.out)
    if a.new: sources(a.new, "N_", a.out)
if __name__ == "__main__": main()
