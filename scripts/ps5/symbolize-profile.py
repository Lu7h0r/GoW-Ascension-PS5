#!/usr/bin/env python3
"""Sums a PS5 profile.log (v00.10's profiler, ps5/kit/ps5_kit.c) by function and by kind of work.

    python3 scripts/ps5/symbolize-profile.py <profile.log> <linked ELF: ~/gowa-build/oelf/ps5-vXX.YY.elf> [--top N]

For every "== profile" report: the code buckets ("  code 0x... N samples") named with llvm-symbolizer and summed per
function, then per kind (lifted SPU code, the SPU runtime, the RSX walker and renderer, the PPU's lifted code, the
system's code, ...); the system's code by its caller ("  sys 0x... from 0x..."); each busy thread's own hot spots.
The load bias comes from the report's "eh_frame_hdr at" against the ELF's .eh_frame_hdr.
"""
import collections
import re
import shutil
import subprocess
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from importlib import import_module

section_addr = import_module("symbolize-threads").section_addr


def kind_of(name):
    if name.startswith("[sys"):
        return "system (libkernel, libc)"
    if name.startswith("jobmod_") or re.match(r"^(spu_)?img\d+_", name) or "_spu_func_" in name:
        return "SPU lifted code"
    if name.startswith(("spu_", "mfc_", "spurs_", "wkl_", "zp_", "Spurs", "cellSpurs", "spu", "yz_")):
        return "SPU runtime"
    if name.startswith(("rsx_", "gcm_", "ld_", "cellGcm", "rsx", "get_pso", "texture_", "vkd3d", "d3d12", "radv_",
                        "vk_", "ps4_d3d12", "ps5_d3d12")):
        return "RSX walker and renderer"
    if name.startswith(("func_", "ppu_", "lv2_", "sys_", "cell")):
        return "PPU code and HLE"
    if name.startswith("__emutls") or name == "unw_getcontext":
        return "emulated thread-locals"
    return "other"


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    top = 40
    if "--top" in sys.argv:
        top = int(sys.argv[sys.argv.index("--top") + 1])
        args = [a for a in args if a != str(top)]
    if len(args) != 2:
        sys.exit(__doc__)
    text = open(args[0], encoding="utf-8", errors="replace").read()
    elf = args[1]
    eh_link = section_addr(elf, ".eh_frame_hdr")
    reports = [r for r in re.split(r"(?m)^== profile: ", text) if r.strip()]
    tool = shutil.which("llvm-symbolizer-22") or shutil.which("llvm-symbolizer")
    for rep in reports:
        m = re.search(r"eh_frame_hdr at (?:0x)?([0-9a-f]+)", rep)
        if not m:
            continue
        bias = int(m.group(1), 16) - eh_link
        lo, hi = bias, bias + eh_link
        head = rep.splitlines()[0]
        buckets = [(int(a, 16), int(n)) for a, n in re.findall(r"(?m)^  code 0x([0-9a-f]+)(?: \[[^\]]*\])? +(\d+) samples", rep)]
        sysrows = [(int(a, 16), s, int(c, 16), int(v or "0", 16), int(n)) for a, s, c, v, n in
                   re.findall(r"(?m)^  sys 0x([0-9a-f]+)((?: \[[^\]]*\])?) from 0x([0-9a-f]+)(?: via 0x([0-9a-f]+))? +(\d+) samples", rep)]
        addrs = sorted({a for a, _ in buckets if lo <= a < hi} | {c for _, _, c, _, _ in sysrows if lo <= c < hi} |
                       {v for _, _, _, v, _ in sysrows if lo <= v < hi})
        # a bucket is named by its middle (its first bytes may be the previous function's end); a caller (a return
        # address) by itself
        callers = {c for _, _, c, _, _ in sysrows} | {v for _, _, _, v, _ in sysrows}
        out = subprocess.run([tool, f"--obj={elf}", "--functions=linkage", "--demangle", "--inlining=false"],
                             input="".join(f"{a - bias + (0 if a in callers else 32):#x}\n" for a in addrs),
                             capture_output=True, text=True).stdout
        blocks = [b.split("\n") for b in out.strip().split("\n\n")]
        names = {a: (b[0] if b and b[0] else "?") for a, b in zip(addrs, blocks)}
        sysname = {}
        for a, n in re.findall(r"(?m)^  code 0x([0-9a-f]+) \[([^\]]*)\]", rep):
            sysname[int(a, 16)] = n

        def name(a):
            if lo <= a < hi:
                return names.get(a, "?")
            return f"[sys {sysname.get(a, hex(a))}]"

        total = sum(n for _, n in buckets)
        m2 = re.match(r"(\d+) samples", head)
        all_n = int(m2.group(1)) if m2 else total
        per_fn = collections.Counter()
        per_kind = collections.Counter()
        for a, n in buckets:
            fn = name(a)
            per_fn[fn] += n
            per_kind[kind_of(fn)] += n
        print(f"== profile: {head}")
        print(f"   the listed buckets hold {total} of {all_n} samples ({100.0 * total / max(all_n, 1):.1f}%)")
        print("   by kind:")
        for k, n in per_kind.most_common():
            print(f"     {100.0 * n / max(all_n, 1):5.1f}%  {k}")
        print(f"   top {top} functions:")
        for fn, n in per_fn.most_common(top):
            print(f"     {100.0 * n / max(all_n, 1):5.1f}%  {fn[:110]}")
        if sysrows:
            calls = collections.Counter()
            for a, s, c, v, n in sysrows:
                calls[(s.strip() or hex(a), name(c) if c else "?", name(v) if v else "")] += n
            print("   the system's code by caller (and its caller):")
            for (s, c, v), n in calls.most_common(30):
                print(f"     {100.0 * n / max(all_n, 1):5.1f}%  {s:34} <- {c[:60]}{'  <- ' + v[:60] if v else ''}")
        for line in rep.splitlines():
            if line.startswith("  thread "):
                print("   " + re.sub(r"0x([0-9a-f]{5,})", lambda mm: (name(int(mm.group(1), 16))[:60]), line.strip()))
        # v00.26's job tags: every sample of a thread that bound an SPU context, by the job module resident then
        # (all its time: the job's own code, the runtime's DMA/dispatch/waits, the system calls it made)
        tagrows = [(int(t, 16), int(a, 16), int(n)) for t, a, n in
                   re.findall(r"(?m)^  tagcode 0x([0-9a-f]+) 0x([0-9a-f]+) (\d+)$", rep)]
        if tagrows:
            per_tag = collections.Counter()
            tag_kind = collections.defaultdict(collections.Counter)
            tag_fn = collections.defaultdict(collections.Counter)
            for t, a, n in tagrows:
                fn = name(a)
                per_tag[t] += n
                tag_kind[t][kind_of(fn)] += n
                tag_fn[t][fn] += n
            tagged = sum(per_tag.values())
            print(f"   by job (threads running SPU code: {tagged} samples, {100.0 * tagged / max(all_n, 1):.1f}% of all):")
            for t, n in per_tag.most_common(24):
                kinds = ", ".join(f"{k.split(' (')[0]} {100.0 * c / max(all_n, 1):.1f}%"
                                  for k, c in tag_kind[t].most_common(4))
                print(f"     {100.0 * n / max(all_n, 1):5.1f}%  {tag_name(t):44} {kinds}")
                fns = ", ".join(f"{f[:44]} {100.0 * c / max(all_n, 1):.1f}%" for f, c in tag_fn[t].most_common(5))
                print(f"              {fns}")
        print()


def jobmod_names():
    """Job module overlay ids: 200 + the index among the sorted jobmod names (tools/jobmods_carve.py)."""
    import glob
    import os
    d = os.path.expanduser(os.environ.get("GOWA_SPU_SRC", "~/gowa-build/src/gowa/ascension/src/spu"))
    return sorted(os.path.basename(p) for p in glob.glob(os.path.join(d, "jobmod_*")))


_JOBMODS = None


def tag_name(t):
    global _JOBMODS
    if _JOBMODS is None:
        _JOBMODS = jobmod_names()
    ovl, img = t & 0xFFFF, t >> 16
    if t == 0xFFFFFFFF:
        return "(no context bound)"
    o = (_JOBMODS[ovl - 200] if 200 <= ovl < 200 + len(_JOBMODS) else f"overlay {ovl}") if ovl else "no overlay"
    return f"{o} (image {img})"


if __name__ == "__main__":
    main()
