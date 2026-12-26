#!/usr/bin/env python3
"""Names the code addresses in a PS5 thread dump (the lab's "threads", hang.log) or profile.log.

    python3 scripts/ps5/symbolize-threads.py <dump or profile.log> <linked ELF: ~/gowa-build/oelf/ps5-vXX.YY.elf>

The dump says where the image's .eh_frame_hdr is ("eh_frame_hdr at 0x..."); the ELF has its link address; the
difference is the load bias. Lines "  0x<addr>" (stack code addresses) and "  code 0x<addr> ..." (profile buckets)
get the function's name (llvm-symbolizer); "rip 0x..." in a thread line too, when it is the eboot's.
"""
import re
import shutil
import struct
import subprocess
import sys


def section_addr(elf_path, name):
    with open(elf_path, "rb") as f:
        head = f.read(64)
        e_shoff, = struct.unpack_from("<Q", head, 0x28)
        e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", head, 0x3A)
        f.seek(e_shoff)
        headers = [struct.unpack("<IIQQQQIIQQ", f.read(e_shentsize)[:64]) for _ in range(e_shnum)]
        f.seek(headers[e_shstrndx][4])
        names = f.read(headers[e_shstrndx][5])
    for h in headers:
        if names[h[0]:names.index(b"\0", h[0])].decode() == name:
            return h[3]
    sys.exit(f"{elf_path}: no {name}")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    text = open(sys.argv[1], encoding="utf-8", errors="replace").read()
    elf = sys.argv[2]
    m = re.search(r"eh_frame_hdr at (?:0x)?([0-9a-f]+)", text)
    if not m:
        sys.exit("no 'eh_frame_hdr at' in the file")
    eh_link = section_addr(elf, ".eh_frame_hdr")
    bias = int(m.group(1), 16) - eh_link
    code_lo, code_hi = bias, bias + eh_link
    found = sorted({int(a, 16) for a in re.findall(r"0x([0-9a-f]{5,})", text)})
    addrs = [a for a in found if code_lo <= a < code_hi]
    tool = shutil.which("llvm-symbolizer-22") or shutil.which("llvm-symbolizer")
    out = subprocess.run([tool, f"--obj={elf}", "--functions=linkage", "--demangle", "--inlining=false"],
                         input="".join(f"{a - bias:#x}\n" for a in addrs), capture_output=True, text=True).stdout
    blocks = [b.split("\n") for b in out.strip().split("\n\n")]
    names = {a: (b[0] if b and b[0] else "?") for a, b in zip(addrs, blocks)}

    def name_of(match):
        a = int(match.group(1), 16)
        return f"{match.group(0)} [{names[a][:90]}]" if a in names else match.group(0)

    print(f"load bias {bias:#x}")
    for line in text.splitlines():
        print(re.sub(r"0x([0-9a-f]{5,})", name_of, line))


if __name__ == "__main__":
    main()
