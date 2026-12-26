"""The one guest load of the gcm ref word (func_00375A50, the frame's fence wait) by its own name (v00.95; run after a relift, idempotent).

usage: python3 tools/refpoll_patch.py src/recomp-wb

With PPU_VM_BARE (ppu_vm_fast.h) an inline load is the bare MOVBE; a read of that word must still ask for the next fence
(cellGcm_ref_on_poll). The control registers' address is at 0x9BE004 (cellGcmGetControlRegister's result, 0x9C0000 - 0x1FFC);
only this function reads +8 through it (counted on the console too: one caller).
"""
import glob, os, sys
DECL = "#ifndef PPU_VM_BARE   /* tools/refpoll_patch.py: ppu_vm_fast.h has it there, a function */\n#define vm_read32_ref(a) vm_read32(a)\n#endif\n"
A = "r3_ = vm_read32(r3_ + -0x1FFC);"; B = "r3_ = vm_read32(r3_ + 0x8);"
for p in sorted(glob.glob(sys.argv[1] + "/ppu_recomp_*.cpp")):
    t = open(p, encoding="latin-1", newline="").read()
    i = t.find("void func_00375A50(ppu_context* ctx) {")
    if i < 0: continue
    e = t.index("\n}", i); body = t[i:e]
    if "vm_read32_ref(r3_ + 0x8)" in body: print("already patched"); break
    a = body.index(A); b = body.index(B, a)
    assert b - a < 700 and body.count(A) == 1
    body = body[:b] + B.replace("vm_read32(", "vm_read32_ref(") + body[b + len(B):]
    t = t[:i] + body + t[e:]
    k = t.index('#include "ppu_recomp.h"'); k = t.index("\n", k) + 1
    t = t[:k] + DECL + t[k:]
    open(p + ".tmp", "w", encoding="latin-1", newline="").write(t); os.replace(p + ".tmp", p); print("patched", p); break
else: sys.exit("func_00375A50 not found")
