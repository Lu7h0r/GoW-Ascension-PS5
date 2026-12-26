"""Cross-fragment tail calls as real jumps (v00.95; run after a relift, after deadflags_patch.py; idempotent).

usage: python3 tools/tailcall_patch.py src/recomp-wb

The lifter ends a fragment that runs on into another one with `g_trampoline_fn = func_X; return;`, and every guest call is
followed by a loop that runs what is pending (a load, a test and a branch at each of 73,000 call sites). func_X has the
caller's own signature, so clang's musttail makes the hand-off one jump that cannot grow the stack. No lifted function then
returns with anything pending, and the loops after the calls go. The runtime's own loops (ppu_loader.cpp) stay and find nothing.
"""
import glob, os, re, sys
DECL = ("#if defined(__clang__)   /* tools/tailcall_patch.py */\n#define PPU_TAIL(f) __attribute__((musttail)) return f(ctx)\n"
        "#else\n#error \"tools/tailcall_patch.py: these sources need clang's musttail\"\n#endif\n")
SET = re.compile(r"g_trampoline_fn = \(void\(\*\)\(void\*\)\)(func_[0-9A-F]{8});")
GAP = re.compile(r"(?:[\s{}]|ctx->[a-z_]+(?:\[\d+\])?(?:\.\w+)? = [^;{}]*;)*return;")
DR = re.compile(r"(\bfunc_[0-9A-F]{8}\(ctx\);|\bps3_indirect_call\(ctx\);) DRAIN_TRAMPOLINE\(ctx\);")
nt = nd = left = 0; out = []
# ppu_native.cpp too: its tuned copies of the hot functions are called by these, and one that still left a hand-off
# pending would return to a caller that no longer looks for it
for p in sorted(glob.glob(sys.argv[1] + "/ppu_recomp_*.cpp")) + glob.glob(sys.argv[1] + "/ppu_native.cpp"):
    t = open(p, encoding="latin-1", newline="").read()
    if "PPU_TAIL(" in t: print("already patched", p); continue
    parts = []; pos = 0
    for m in SET.finditer(t):
        g = GAP.match(t, m.end())
        if not g: sys.exit("%s: no plain return after the hand-off at %d: %r" % (p, m.start(), t[m.start():m.start() + 200]))
        parts.append(t[pos:m.start()]); parts.append(t[m.end():g.end() - 7].lstrip(" ")); parts.append("PPU_TAIL(%s);" % m.group(1))
        pos = g.end(); nt += 1
    parts.append(t[pos:]); t = "".join(parts)
    t, n = DR.subn(r"\1", t); nd += n
    left += len(re.findall(r"; *DRAIN_TRAMPOLINE\(ctx\);", t)) + len(re.findall(r"^\s*DRAIN_TRAMPOLINE\(ctx\);", t, re.M))
    k = t.index('#include "ppu_recomp.h"'); k = t.index("\n", k) + 1
    out.append((p, t[:k] + DECL + t[k:]))
if left: sys.exit("%d checks of an unknown shape are left; nothing written" % left)
for p, t in out:
    open(p + ".tmp", "w", encoding="latin-1", newline="").write(t); os.replace(p + ".tmp", p)
print("%d hand-offs are jumps, %d checks removed" % (nt, nd))
