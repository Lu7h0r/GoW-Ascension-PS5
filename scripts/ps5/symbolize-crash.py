#!/usr/bin/env python3
"""Names the code addresses in the PS5 title's crash.log (ps5/kit/ps5_kit.c's crash handler).

    python3 scripts/ps5/symbolize-crash.py <crash.log> <linked ELF: ~/gowa-build/oelf/ps5-vXX.YY.elf>

The crash log has the runtime address of .eh_frame_hdr ("image: eh_frame_hdr at 0x..."); the ELF has its link
address, and the difference is the load bias. Each address minus the bias goes to llvm-symbolizer (WSL:
llvm-symbolizer-22). The log is appended across runs and builds: every "== crash" report gets its own bias, and
only the newest report is meant for this ELF (--all: every report, each with its own bias).
"""
import re
import shutil
import struct
import subprocess
import sys


def section_addr(elf_path, name):
    with open(elf_path, "rb") as f:
        data = f.read(64)
        if data[:4] != b"\x7fELF" or data[4] != 2:
            sys.exit(f"{elf_path}: not a 64-bit ELF")
        e_shoff, = struct.unpack_from("<Q", data, 0x28)
        e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 0x3A)
        f.seek(e_shoff)
        headers = [struct.unpack("<IIQQQQIIQQ", f.read(e_shentsize)[:64]) for _ in range(e_shnum)]
        strtab = headers[e_shstrndx]
        f.seek(strtab[4])
        names = f.read(strtab[5])
    for h in headers:
        end = names.index(b"\0", h[0])
        if names[h[0]:end].decode() == name:
            return h[3]
    sys.exit(f"{elf_path}: no {name} section")


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 2:
        sys.exit(__doc__)
    log, elf = args
    text = open(log, encoding="utf-8", errors="replace").read()
    show_all = "--all" in sys.argv
    reports = re.split(r"(?m)^(?=== crash)", text)
    reports = [r for r in reports if r.startswith("== crash")]
    if not reports:
        sys.exit("no '== crash' report in the log")
    if not show_all:
        print(f"(the newest of {len(reports)} reports; --all for every one)")
        reports = reports[-1:]
    eh_link = section_addr(elf, ".eh_frame_hdr")
    tool = shutil.which("llvm-symbolizer-22") or shutil.which("llvm-symbolizer") or sys.exit("no llvm-symbolizer")
    for rep in reports:
        m = re.search(r"image: eh_frame_hdr at (0x[0-9a-f]+)", rep)
        if not m:
            print(rep)
            continue
        bias = int(m.group(1), 16) - eh_link
        print(f"load bias {bias:#x}")
        for line in rep.splitlines():
            hexes = re.findall(r"0x[0-9a-f]{6,}", line)
            is_code = line.startswith("  0x") or line.startswith("rip ")
            if not hexes or not is_code:
                print(line)
                continue
            link = int(hexes[0], 16) - bias
            if link < 0:
                print(f"{line}    -> not in this image")
                continue
            out = subprocess.run([tool, f"--obj={elf}", "--functions=linkage", "--demangle", "--inlining=false",
                                  f"{link:#x}"], capture_output=True, text=True).stdout.splitlines()
            name = out[0] if out else "?"
            where = out[1] if len(out) > 1 else ""
            print(f"{line}    -> {link:#x} {name} {where}")


if __name__ == "__main__":
    main()
