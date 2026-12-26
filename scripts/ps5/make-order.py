#!/usr/bin/env python3
"""Makes the linker's function order (ps5/cmake/hot-order.txt) from console profiles (profile.log, ps5_kit.c's profiler).

    python3 scripts/ps5/make-order.py <out> <profile.log>=<nm -n of its ELF>=<.eh_frame_hdr VMA hex> [more ...]

The functions with samples, one group after another (the runtime every SPU thread runs, each job module, the PPU's lifted
code, the renderer, the rest), the hottest first in each: the hot 12% of the code lies together, in ~700 pages of 16 KB
rather than scattered over all of the image's 97 MB. ps5-link.sh hands the file to the linker (GOWA_PS5_ORDER=0: not).
"""
import bisect
import collections
import re
import sys


def group(name):
    if re.match(r"^(spu_wws|spu_|mfc_|spurs_|zp_|yz_|__emutls|gcm_note|g_|gowa_|fn_|g6_|pl7|pl_|edge_|ibl_|st_)", name) and "_spu_func_" not in name:
        return "1 runtime"
    m = re.match(r"^(jobmod_[0-9a-f]+)", name)
    if m:
        return "2 " + m.group(1)
    if "_spu_func_" in name:
        return "3 spu"
    name = re.sub(r"^_ZL?\d+", "", name)
    if name.startswith(("func_", "ppu_", "lv2_", "sys_", "cell", "vm_")):
        return "4 ppu"
    if name.startswith(("rsx_", "gcm_", "ld_", "texture_", "d3d12", "vkd3d", "radv_", "vk_")):
        return "5 renderer"
    return "6 other"


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    heat = collections.Counter()
    for spec in sys.argv[2:]:
        log, nm, eh = spec.rsplit("=", 2)
        eh = int(eh, 16)
        syms = sorted((int(p[0], 16), p[2]) for p in (l.rstrip("\n").split(" ", 2) for l in open(nm)) if len(p) == 3 and p[1] in "tTwW")
        keys = [s[0] for s in syms]
        local = collections.Counter()
        for rep in re.split(r"(?m)^== profile: ", open(log, encoding="utf-8", errors="replace").read()):
            m = re.search(r"eh_frame_hdr at (?:0x)?([0-9a-f]+)", rep)
            if not m:
                continue
            bias = int(m.group(1), 16) - eh
            for x, n in re.findall(r"(?m)^  code 0x([0-9a-f]+)\s+(\d+)", rep):
                x = int(x, 16)
                if x < 0x800000000:
                    i = bisect.bisect_right(keys, x - bias + 32) - 1
                    if i >= 0:
                        local[syms[i][1]] += int(n)
        total = sum(local.values()) or 1
        for f, n in local.items():
            heat[f] += n / total      # each profile the same weight
    groups = collections.defaultdict(list)
    for f, h in heat.items():
        groups[group(f)].append((h, f))
    order = sorted(groups, key=lambda g: (g[0], -sum(h for h, _ in groups[g])))
    with open(sys.argv[1], "w", newline="\n") as out:
        for g in order:
            out.write("# %s\n" % g)
            for h, f in sorted(groups[g], reverse=True):
                out.write(f + "\n")
    print("%d functions in %d groups" % (len(heat), len(groups)))


main()
