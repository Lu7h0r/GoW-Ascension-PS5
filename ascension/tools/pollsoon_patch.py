"""Let the kernel's "ask me now" mark (ps3kit/libs/spurs/poll_kick.inc, SPURS_POLL_KICK) reach the Wws job manager.

usage: python tools/pollsoon_patch.py src/spu/spu_wws_pm_at_0077CA80/spu_recomp.c

Puts one line at the entry of the lifted function LS 0x2DE0, the job manager's look at its poll timer. The line does
nothing unless the PPU has just announced work that this SPU would yield to. Idempotent; run it again after a relift.
"""
import os
import sys

FN = "spu_wws_pm_at_0077CA80_spu_func_00002DE0"
LINE = "    { extern void spurs_poll_soon(uint8_t*); spurs_poll_soon(ctx->ls); }   /* tools/pollsoon_patch.py */"


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = sys.argv[1]
    text = open(path, encoding="latin-1", newline="").read()
    head = "void %s(spu_context* ctx) {" % FN
    i = text.find(head)
    if i < 0:
        sys.exit("%s: no %s" % (path, FN))
    i += len(head)
    nl = "\r\n" if text[i:i + 2] == "\r\n" else "\n"
    if text[i:i + len(nl) + len(LINE)] == nl + LINE:
        print("ok: already in")
        return
    text = text[:i] + nl + LINE + text[i:]
    with open(path + ".tmp", "w", encoding="latin-1", newline="") as f:
        f.write(text)
    os.replace(path + ".tmp", path)
    print("ok: %s hooked" % FN)


if __name__ == "__main__":
    main()
