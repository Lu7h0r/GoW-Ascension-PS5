"""Native vector code for the lifted PPU sources (v00.95; run after a relift, after tailcall_patch.py; idempotent).

usage: python3 tools/vmx_native_patch.py src/recomp-wb

1. The lifter's byte and word loops become the ppu_vmx_native.h helpers (a permute was 166 instructions, an lvlx 105).
2. The vector registers a function uses live in locals, as its GPRs do: what is dirty goes back to ctx before a call, a
   return or a tail call, what is still needed is read again after a call. A guest vector op then works on host registers,
   and the byte swaps between two float ops cancel.
3. VSCR's Non-Java bit is never set by this title (no mtvscr in its code, the contexts start at zero): the float helpers
   get a constant 0 for it.
Functions with a jump table, a multi-line block or an unknown use of ctx keep their vector registers in ctx.
"""
import collections, glob, os, re, sys
from concurrent.futures import ProcessPoolExecutor
V = r"&ctx->vr\[(\d+)\]"
def P(s): return re.compile(s)
u8, u16, u32, u64 = (r"\(uint%d_t\*\)" % n for n in (8, 16, 32, 64))
def ptr(n, ty): return r"%s\* ?%s ?= ?\(%s\*\)&ctx->vr\[(\d+)\]; " % (ty, n, ty)
U8, U16, U32, U64 = "uint8_t", "uint16_t", "uint32_t", "uint64_t"
EA = r"\{ uint64_t ea = (.+?); uint32_t sh = \(uint32_t\)\(ea & 0xF\); uint8_t\* m = vm_base \+ \(uint32_t\)\(ea & ~0xFULL\); uint8_t\* d = \(uint8_t\*\)&ctx->vr\[(\d+)\]; for \(int i = 0; i < 16; i\+\+\) d\[i\] = "
R = [
 (P(r"\{ " + ptr("a", U8) + ptr("b", U8) + ptr("c", U8) + ptr("d", U8) + r"uint8_t tmp\[16\]; for \(int i = 0; i < 16; i\+\+\) \{ uint8_t sel = c\[i\] & 0x1F; tmp\[i\] = \(sel < 16\) \? a\[sel\] : b\[sel - 16\]; \} memcpy\(d, tmp, 16\); \}"),
  r"ppu_nv_perm(&ctx->vr[\4], &ctx->vr[\1], &ctx->vr[\2], &ctx->vr[\3]);"),
 (P(EA + r"\(sh \+ \(uint32_t\)i < 16\) \? m\[sh \+ i\] : 0; \}"), r"ppu_nv_lvlx(&ctx->vr[\2], \1);"),
 (P(EA + r"\(\(uint32_t\)i >= 16u - sh\) \? m\[i - \(int\)\(16u - sh\)\] : 0; \}"), r"ppu_nv_lvrx(&ctx->vr[\2], \1);"),
 (P(r"\{ uint8_t b = \(uint8_t\)\(\((.+?)\) & 0xF\); for \(int i = 0; i < 16; i\+\+\) \(\(uint8_t\*\)&ctx->vr\[(\d+)\]\)\[i\] = b \+ i; \}"), r"ppu_nv_iota(&ctx->vr[\2], (uint32_t)(\1) & 0xF);"),
 (P(r"\{ uint8_t b = \(uint8_t\)\(16 - \(\((.+?)\) & 0xF\)\); for \(int i = 0; i < 16; i\+\+\) \(\(uint8_t\*\)&ctx->vr\[(\d+)\]\)\[i\] = b \+ i; \}"), r"ppu_nv_iota(&ctx->vr[\2], 16 - ((uint32_t)(\1) & 0xF));"),
 (P(r"\{ uint32_t\* d = \(uint32_t\*\)&ctx->vr\[(\d+)\]; uint32_t val = \(\(uint32_t\*\)&ctx->vr\[(\d+)\]\)\[([0-3])\]; d\[0\] = d\[1\] = d\[2\] = d\[3\] = val; \}"), r"ppu_nv_spltw(&ctx->vr[\1], &ctx->vr[\2], \3);"),
 (P(r"\{ uint8_t tmp\[32\]; memcpy\(tmp, &ctx->vr\[(\d+)\], 16\); memcpy\(tmp\+16, &ctx->vr\[(\d+)\], 16\); memcpy\(&ctx->vr\[(\d+)\], tmp \+ (\d+), 16\); \}"), r"ppu_nv_sldoi(&ctx->vr[\3], &ctx->vr[\1], &ctx->vr[\2], \4);"),
 (P(r"\{ uint32_t v\[4\]; for\(int i=0;i<4;i\+\+\) v\[i\]=\(uint32_t\)\(int32_t\)(-?\d+); ppu_vstu4\(&ctx->vr\[(\d+)\],v\); \}"), r"ppu_nv_spltisw(&ctx->vr[\2], \1);"),
 (P(r"\{ uint8_t\* p=\(uint8_t\*\)&ctx->vr\[(\d+)\]; uint16_t hv=\(uint16_t\)\(\(int16_t\)(-?\d+)\); for\(int i=0;i<8;i\+\+\)\{ p\[i\*2\]=\(uint8_t\)\(hv>>8\); p\[i\*2\+1\]=\(uint8_t\)hv; \} \}"), r"ppu_nv_spltish(&ctx->vr[\1], \2);"),
 (P(r"\{ " + ptr("d", U64) + ptr("a", U64) + ptr("b", U64) + r"for\(int i=0;i<2;i\+\+\) d\[i\]=a\[i\]&b\[i\]; \}"), r"ppu_nv_and(&ctx->vr[\1], &ctx->vr[\2], &ctx->vr[\3]);"),
 (P(r"\{ " + ptr("d", U64) + ptr("a", U64) + ptr("b", U64) + ptr("c", U64) + r"d\[0\]=\(a\[0\]&~c\[0\]\)\|\(b\[0\]&c\[0\]\); d\[1\]=\(a\[1\]&~c\[1\]\)\|\(b\[1\]&c\[1\]\); \}"), r"ppu_nv_sel(&ctx->vr[\1], &ctx->vr[\2], &ctx->vr[\3], &ctx->vr[\4]);"),
 (P(r"\{ " + ptr("d", U64) + ptr("a", U64) + ptr("b", U64) + r"d\[0\] = a\[0\] \| b\[0\]; d\[1\] = a\[1\] \| b\[1\]; \}"), r"ppu_nv_or(&ctx->vr[\1], &ctx->vr[\2], &ctx->vr[\3]);"),
 (P(r"\{ " + ptr("d", U64) + ptr("a", U64) + ptr("b", U64) + r"d\[0\] = a\[0\] \^ b\[0\]; d\[1\] = a\[1\] \^ b\[1\]; \}"), r"ppu_nv_xor(&ctx->vr[\1], &ctx->vr[\2], &ctx->vr[\3]);"),
 (P(r"\{ " + ptr("d", U64) + ptr("a", U64) + ptr("b", U64) + r"d\[0\]=a\[0\]&~b\[0\]; d\[1\]=a\[1\]&~b\[1\]; \}"), r"ppu_nv_andc(&ctx->vr[\1], &ctx->vr[\2], &ctx->vr[\3]);"),
 (P(r"\{ " + ptr("d", U32) + ptr("a", U32) + ptr("b", U32) + r"uint32_t t\[4\]; t\[0\]=a\[0\]; t\[1\]=b\[0\]; t\[2\]=a\[1\]; t\[3\]=b\[1\]; memcpy\(d, t, 16\); \}"), r"ppu_nv_mrghw(&ctx->vr[\1], &ctx->vr[\2], &ctx->vr[\3]);"),
 (P(r"\{ " + ptr("d", U32) + ptr("a", U32) + ptr("b", U32) + r"uint32_t t\[4\]; t\[0\]=a\[2\]; t\[1\]=b\[2\]; t\[2\]=a\[3\]; t\[3\]=b\[3\]; memcpy\(d, t, 16\); \}"), r"ppu_nv_mrglw(&ctx->vr[\1], &ctx->vr[\2], &ctx->vr[\3]);"),
 (P(r"\{ uint64_t ea = (.+?) & ~0xFULL; vm_raw_ld16\(&ctx->vr\[(\d+)\], ea\); \}"), r"ppu_nv_lvx(&ctx->vr[\2], \1);"),
 (P(r"\{ uint64_t ea = (.+?) & ~0xFULL; vm_raw_st16\(ea, &ctx->vr\[(\d+)\]\); \}"), r"ppu_nv_stvx(\1, &ctx->vr[\2]);"),
]
VSCR = P(r"\b(vmx_v(?:maddfp|nmsubfp|addfp|subfp|maxfp|minfp|refp|rsqrtefp|logefp|exptefp|rfin|rfiz|rfip|rfim)\([^;]*), ctx->vscr\);")
WR = P(r"\b(?:vmx_v\w+|ppu_nv_(?!stvx)\w+|ppu_vstu4)\(&ctx->vr\[(\d+)\]"); RDONLY = P(r"ppu_nv_stvx\(|vm_stvlx\(|vm_stvrx\(|VM_RAW_ST\(")
ANY = P(r"ctx->vr\[(\d+)\]"); D2 = P(r"\bd ?= ?\(uint\d+_t\*\)&ctx->vr\[(\d+)\]")
HEAD = P(r"^void ((?:func|ppn)_[0-9A-Fa-f]+)\(ppu_context\* ctx\) \{"); LAB = P(r"^(loc_[0-9A-Fa-f]+):"); GO = P(r"goto (loc_[0-9A-Fa-f]+);")
CALL = P(r"\bfunc_[0-9A-F]{8}\(ctx\);|\bps3_indirect_call\(ctx\);|\blv2_syscall\(ctx\);"); TAIL = P(r"\bPPU_TAIL\(func_[0-9A-F]{8}\);|\breturn;")
LEFT = P(r"\bctx\b(?!->)")
def bits(l, rx):
    v = 0
    for m in rx.finditer(l): v |= 1 << int(m.group(1))
    return v
def regs(v): return [i for i in range(32) if v >> i & 1]
def convert(body, stat):
    """body: the function's lines (without head and closing brace). Returns the new lines, or None to keep them."""
    if not any("ctx->vr[" in l for l in body): return None
    n = len(body); s = [l.strip() for l in body]; lab = {}
    ppn = [("ppn_" in x) for x in s]
    for i, l in enumerate(s):
        if l.startswith("switch") or l.startswith("case ") or l.startswith("}") or (l.endswith("{")): stat["jump table or block"] += 1; return None
        m = LAB.match(l)
        if m: lab[m.group(1)] = i
        if not ppn[i] and LEFT.search(TAIL.sub("", CALL.sub("", l))): stat["other use of ctx"] += 1; return None
        if "ctx->vr" in ANY.sub("", l): stat["odd vr use"] += 1; return None
    first = 0
    while first < n and (s[first].startswith(("uint64_t r", "uint32_t cr_", "uint32_t xer_", "double f", "int _sk", "uint64_t ctr", "uint32_t ctr")) or ppn[first] or not s[first]): first += 1
    nodes = []
    for i, l in enumerate(s):
        m = ANY.findall(l); used = 0
        for x in m: used |= 1 << int(x)
        W = 0
        if used:
            w = WR.search(l)
            if w and l.count("&ctx->vr[" ) >= 1 and len(WR.findall(l)) == 1:
                W = 1 << int(w.group(1)); r = bits(l[:w.start()] + l[w.end():], ANY); kill = W
            elif RDONLY.search(l): r = used; kill = 0
            elif D2.search(l) and l.count("; d[") + l.count("memcpy(d,") : W = used; r = used; kill = 0
            else: W = used; r = used; kill = 0
        else: r = kill = 0
        cond = l.startswith("if "); succ = [lab[g] for g in GO.findall(l) if g in lab]
        if len(succ) != len(GO.findall(l)): stat["no label"] += 1; return None
        end = bool(TAIL.search(l)) and not ppn[i]; call = bool(CALL.search(l))
        fall = not ((end or GO.search(l)) and not cond)
        if cond and "{" not in l and call: stat["bare if"] += 1; return None
        if fall and i + 1 < n: succ.append(i + 1)
        off_end = fall and i + 1 == n
        nodes.append((r, W, kill, succ, call, end or off_end, cond, off_end))
    DI = [0] * n; pred_work = list(range(n)); inw = [True] * n
    while pred_work:                                     # may be dirty, forward
        i = pred_work.pop(0); inw[i] = False
        r, W, kill, succ, call, end, cond, oe = nodes[i]
        o = (0 if call and not cond else DI[i]) | W
        for t in succ:
            if o & ~DI[t]:
                DI[t] |= o
                if not inw[t]: inw[t] = True; pred_work.append(t)
    pred = [[] for _ in range(n)]
    for i, x in enumerate(nodes):
        for t in x[3]: pred[t].append(i)
    LI = [0] * n; work = list(range(n)); inw = [True] * n
    def out(i):
        o = 0
        for t in nodes[i][3]: o |= LI[t]
        return o
    while work:                                          # live, backward; a store of a dirty register reads its local
        i = work.pop(); inw[i] = False
        r, W, kill, succ, call, end, cond, oe = nodes[i]
        o = out(i)
        if call and not cond: o = 0
        v = (o & ~(0 if cond else kill)) | r
        if call or end: v |= (DI[i] | (W if False else 0))
        if v != LI[i]:
            LI[i] = v
            for p in pred[i]:
                if not inw[p]: inw[p] = True; work.append(p)
    if any((x[4] or x[5]) and x[1] for x in nodes): stat["vector op on a call line"] += 1; return None
    new = []; used = 0
    for i, l in enumerate(body):
        r, W, kill, succ, call, end, cond, oe = nodes[i]
        if ppn[i]: new.append(l); continue
        x = ANY.sub(lambda m: "v%s_" % m.group(1), l)
        for g in ANY.findall(l): used |= 1 << int(g)
        st = "".join("ctx->vr[%d] = v%d_; " % (k, k) for k in regs(DI[i])); used |= DI[i]
        if call:
            ld = "".join(" v%d_ = ctx->vr[%d];" % (k, k) for k in regs(out(i))); used |= out(i)
            stat["reload"] += len(regs(out(i)))
            if st or ld: x = CALL.sub(lambda m: "{ " + st + m.group(0) + ld + " }", x)
            stat["store"] += len(regs(DI[i]))
        if end and st:
            if not call: stat["store"] += len(regs(DI[i]))
            if oe and not TAIL.search(x): x = x.rstrip("\r\n") + " " + st + "\n"
            else: x = TAIL.sub(lambda m: "{ " + st + m.group(0) + " }", x)
        new.append(x)
    e = LI[first] if first < n else 0
    if any(LI[k] & ~e for k in range(first)): return None
    decl = ["    ppu_v128 v%d_%s;\n" % (k, " = ctx->vr[%d]" % k if e >> k & 1 else "") for k in regs(used)]
    stat["functions with vector registers in locals"] += 1; stat["entry loads"] += len(regs(e))
    return new[:first] + decl + new[first:]
DECL = '#include "ppu_vmx_native.h"   /* tools/vmx_native_patch.py */\n'
def one(p):
    t = open(p, encoding="latin-1", newline="").read(); stat = collections.Counter()
    if "ppu_vmx_native.h" in t: return p, None, stat
    for k, (rx, to) in enumerate(R):
        t, n = rx.subn(to, t); stat["op " + re.match(r"\w+", to).group(0)] += n
    while True:
        t, n = VSCR.subn(r"\1, 0u);", t); stat["constant vscr"] += n
        if not n: break
    L = t.splitlines(True); out = []; i = 0
    while i < len(L):
        if HEAD.match(L[i]):
            j = i + 1
            while not L[j].startswith("}"): j += 1
            b = convert(L[i + 1:j], stat)
            out.append(L[i]); out += b if b is not None else L[i + 1:j]; out.append(L[j]); i = j + 1
        else: out.append(L[i]); i += 1
    t = "".join(out)
    a = '#include "ppu_vmx.h"'; k = t.index(a); k = t.index("\n", k) + 1
    return p, t[:k] + DECL + t[k:], stat
def main():
    S = collections.Counter()
    with ProcessPoolExecutor(8) as ex:
        res = list(ex.map(one, sorted(glob.glob(sys.argv[1] + "/ppu_recomp_0*.cpp")) + glob.glob(sys.argv[1] + "/ppu_native.cpp")))
    for p, t, st in res:
        S += st
        if t is None: print("already patched", p); continue
        open(p + ".tmp", "w", encoding="latin-1", newline="").write(t); os.replace(p + ".tmp", p)
    for k, v in sorted(S.items()): print("%8d %s" % (v, k))
if __name__ == "__main__": main()
