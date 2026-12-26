#!/usr/bin/env python3
"""Where a PS5 profile's samples fall inside lifted SPU code: by function and SPU label, and the hottest lines.

    python3 scripts/ps5/profile-lines.py <profile.log> <linked ELF: ~/gowa-build/oelf/ps5-vXX.YY.elf> [match] [--top N]

Needs a build with line tables for the lifted SPU code (ASCENSION_SPU_LINE_TABLES, on in the PS5 build since v00.22).
Uses the reports of the newest build in the log (the console appends: the reports whose "eh_frame_hdr at" is the last
report's). Each code bucket's address goes through llvm-symbolizer to a line of a spu_recomp.c; the line is charged to
the SPU label (loc_XXXX) it sits under in its function. `match`: only functions whose name contains it ("73E0").
"""
import collections
import os
import re
import shutil
import subprocess
import sys
from importlib import import_module

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
section_addr = import_module("symbolize-threads").section_addr


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    top = int(sys.argv[sys.argv.index("--top") + 1]) if "--top" in sys.argv else 30
    if "--top" in sys.argv:
        args.remove(str(top))
    if len(args) < 2:
        sys.exit(__doc__)
    log, elf = args[0], args[1]
    match = args[2] if len(args) > 2 else ""
    text = open(log, encoding="utf-8", errors="replace").read()
    reports = re.split(r"(?m)^(?=== profile)", text)
    reports = [r for r in reports if r.startswith("== profile")]
    last = re.search(r"eh_frame_hdr at (?:0x)?([0-9a-f]+)", reports[-1]).group(1)
    reports = [r for r in reports if re.search(r"eh_frame_hdr at (?:0x)?" + last + r"\b", r)]
    eh_link = section_addr(elf, ".eh_frame_hdr")
    bias = int(last, 16) - eh_link
    buckets = collections.Counter()
    total = 0
    for r in reports:
        total += int(re.search(r"== profile: (\d+) samples", r).group(1))
        for a, n in re.findall(r"(?m)^  code 0x([0-9a-f]+)\s+(\d+) samples", r):
            a = int(a, 16)
            if a < 0x800000000:
                buckets[a] += int(n)
    tool = shutil.which("llvm-symbolizer-22") or shutil.which("llvm-symbolizer")
    addrs = sorted(buckets)
    out = subprocess.run([tool, "--obj", elf, "--functions=linkage", "--no-demangle"],
                         input="".join(f"{a - bias + 32:#x}\n" for a in addrs), capture_output=True, text=True).stdout
    blocks = [b for b in out.split("\n\n") if b.strip()]
    files = {}
    by_label = collections.Counter()
    by_line = collections.Counter()
    for a, b in zip(addrs, blocks):
        parts = b.strip().split("\n")
        # inlined code comes as frames, innermost first: the last frame is the function the code is in, with the
        # line of spu_recomp.c the helper was inlined at
        fn, loc = (parts[-2], parts[-1]) if len(parts) >= 2 else (parts[0], "??:0")
        if match and match not in fn:
            continue
        m = re.match(r"(.*):(\d+):\d+$", loc)
        if not m or not m.group(1).endswith("spu_recomp.c"):
            by_label[(fn, "(not a lifted line: " + loc.rsplit("/", 1)[-1] + ")")] += buckets[a]
            continue
        path, line = m.group(1), int(m.group(2))
        if path not in files:
            p = path if os.path.exists(path) else os.path.expanduser("~" + path[path.index("/gowa-build"):]) \
                if "/gowa-build" in path else path
            try:
                lines = open(p, encoding="utf-8", errors="replace").read().split("\n")
            except OSError:
                lines = []
            labels = []
            cur = "(entry)"
            for i, l in enumerate(lines):
                mm = re.match(r"^(loc_[0-9A-Fa-f]+(?:_fim)?):", l)
                if mm:
                    cur = mm.group(1)
                elif l.startswith("void "):
                    cur = "(entry)"
                labels.append(cur)
            files[path] = (lines, labels)
        lines, labels = files[path]
        lab = labels[line - 1] if 0 < line <= len(labels) else "?"
        by_label[(fn, lab)] += buckets[a]
        by_line[(path, line)] += buckets[a]
    print(f"{len(reports)} reports of the build at eh_frame_hdr {last}, {total} samples; lifted lines"
          f"{' in functions matching ' + repr(match) if match else ''}:")
    for (fn, lab), n in by_label.most_common(top):
        print(f"  {100.0 * n / total:5.2f}%  {fn}  {lab}")
    print("hottest lines:")
    for (path, line), n in by_line.most_common(min(top, 20)):
        src = files[path][0][line - 1].strip() if files[path][0] and line <= len(files[path][0]) else ""
        print(f"  {100.0 * n / total:5.2f}%  {os.path.basename(os.path.dirname(path))}:{line}  {src[:110]}")


if __name__ == "__main__":
    main()
