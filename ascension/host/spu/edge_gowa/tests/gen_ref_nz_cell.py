#!/usr/bin/env python3
"""The reference code for the noise cell native (test_nz_cell.c): the pixel loop 0x63B4 copied out of
src/spu/jobmod_0be5cb89a80c_e41E8/spu_recomp.c. Its four calls of the noise routine run ref_fn_00004930 and
ref_fn_00004AB0 (gen_ref_nz.py's), or with NZ_REF_NATIVE the four-point native NZ/4930, as a build without the cell
native runs them.

    python3 gen_ref_nz_cell.py <spu_recomp.c> <out.inc>

ref_fn_000063B4(ctx): the loop as lifted from its entry to its transfer to 0x6A90 (the hooks' and g6_noise.c's lines
dropped); the interrupt test at the back edge is left out (the test has no interrupt pending)."""
import re
import sys

MOD = "jobmod_0be5cb89a80c_e41E8"


def main():
    src, out = sys.argv[1], sys.argv[2]
    lines = open(src, encoding="utf-8").read().split("\n")
    head = f"void {MOD}_spu_func_000063B4(spu_context* ctx) {{"
    lo = lines.index(head)
    hi = next(j for j in range(lo + 1, len(lines)) if lines[j] == "}")
    res = ["static void ref_fn_000063B4(spu_context* ctx) {"]
    calls = back = xfer = 0
    for l in lines[lo + 1:hi]:
        if "/* EDGE_NATIVE */" in l or "gowa_g6_cell_63b4(ctx)" in l:
            continue
        if f"{MOD}_spu_func_00004930(ctx)" in l:
            calls += 1
            res.append("    ref_call_4930(ctx);")
            continue
        if "goto loc_000063B4" in l:
            back += 1
            res.append("    if (spu_xw(_r89) == 0) goto loc_000063B4;")
            continue
        if f"SPU_XFER(ctx, 0x6A90, {MOD}_spu_func_00006A90)" in l:
            xfer += 1
            res.append("    return;")
            continue
        if MOD in l or "SPU_" in l or "goto" in l:
            sys.exit("0x63B4: unexpected line: " + l)
        res.append(l)
    res.append("}")
    if (calls, back, xfer) != (4, 1, 1):
        sys.exit(f"0x63B4: calls {calls}, back edges {back}, transfers {xfer}")
    open(out, "w").write("\n".join(res) + "\n")


main()
