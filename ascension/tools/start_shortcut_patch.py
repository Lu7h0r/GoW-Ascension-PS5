#!/usr/bin/env python3
"""start_shortcut_patch.py <recomp folder>: one call at the start of func_001105F8, the function that turns a chosen "shortcut"
(the title's own developer list: 126 starts, the first 30 are the chapters) into a load request. The call goes to
gowa_start_shortcut (host/ascension_vram_guard.cpp), which does nothing unless GOWA_START_SHORTCUT is set. Run again after every
regeneration of the lifted sources; a second run changes nothing. It reads ctx->gpr[3] only and writes guest memory only, which
is what register-allocated (IPRA) code allows at a function's entry."""
import os, sys
HEAD = "void func_001105F8(ppu_context* ctx) {\n"
CALL = "    { extern void gowa_start_shortcut(unsigned); gowa_start_shortcut((unsigned)ctx->gpr[3]); }   /* start_shortcut_patch.py */\n"
n = 0
for f in sorted(os.listdir(sys.argv[1])):
    if not f.endswith(".cpp"): continue
    p = os.path.join(sys.argv[1], f); s = open(p, encoding="utf-8", newline="").read()
    if HEAD not in s: continue
    if HEAD + CALL in s: print(f, "has it"); n += 1; continue
    s = s.replace(HEAD, HEAD + CALL, 1); open(p + ".tmp", "w", encoding="utf-8", newline="").write(s); os.replace(p + ".tmp", p); print(f, "patched"); n += 1
sys.exit(0 if n == 1 else "func_001105F8 found %d times" % n)
