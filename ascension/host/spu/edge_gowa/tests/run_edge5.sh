#!/usr/bin/env bash
# edge5: builds and runs test_edge5 on this PC (AVX2 + FMA, WSL): plugins 0x74E6F0, 0x7541C0 and 0x751B20 lifted as
# they are (ref_*, the EDGE_NATIVE lines taken out) and as the game builds them (hk_*, tools/edge_hooks.py's hooks in),
# with the plugins' own defines (SPU_XFLOAT_RESULT_CHECK; the PS5 build compiles them for Zen 2: AVX2, FMA).
# The plugin images come from the game's EBOOT.ELF (EBOOT=..., default ~/gowa-build/work/pristine/EBOOT.ELF).
#   bash host/spu/edge_gowa/tests/run_edge5.sh [trials] [A|B|C|AB...]     TIME=1: timings too; PIN="taskset -c 2"
#   NEG=1: also builds four deliberately broken copies of the natives and checks that each one is caught.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="${ASC:-$(cd "$HERE/../../../.." && pwd)}"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge5-test"
EBOOT="${EBOOT:-$HOME/gowa-build/work/pristine/EBOOT.ELF}"
CC="${CC:-clang-22}"
mkdir -p "$OUT/img"
python3 - "$EBOOT" "$OUT/img" <<'EOF'
import struct, sys
d = open(sys.argv[1], "rb").read()
phoff, = struct.unpack(">Q", d[0x20:0x28]); phentsize, phnum = struct.unpack(">HH", d[0x36:0x3A])
for name, ea, size in (("pl74E6F0", 0x71BA70, 0x900), ("pl7541C0", 0x721540, 0x600), ("pl751B20", 0x71EEA0, 0xC00)):
    for i in range(phnum):
        typ, flags, off, vaddr, paddr, filesz, memsz, align = struct.unpack(">IIQQQQQQ", d[phoff + i * phentsize: phoff + (i + 1) * phentsize])
        if typ == 1 and vaddr <= ea and ea + size <= vaddr + filesz:
            open(f"{sys.argv[2]}/{name}.bin", "wb").write(d[off + ea - vaddr: off + ea - vaddr + size])
            break
    else:
        sys.exit(f"{name}: not in the ELF")
EOF
FLAGS=(-O2 -std=gnu17 -march=x86-64-v3 -mtune=znver2 -msse4.1 -mfma -ffp-contract=off -frounding-math -w
       -DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LIFTED_TU -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT -DSPU_XFLOAT_RESULT_CHECK
       -DEDGE_NATIVE_CHECK=1)
INCS=(-I"$ASC/host/spu" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu"
      -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -include "$KIT/runtime/platform/ps3_declspec.h")
MODS=(pic_0071BA70 pic_00721540 pic_0071EEA0)
build() {   # $1: an include dir searched first (the broken copies), $2: the binary
    local pre=() objs=()
    [ -n "$1" ] && pre=(-I"$1")
    for m in "${MODS[@]}"; do
        local src="$ASC/src/spu/$m/spu_recomp.c"
        mkdir -p "$OUT/ref/$m" "$OUT/hk/$m"
        grep -v "/\* EDGE_NATIVE \*/" "$src" | sed "s/\b${m}_/ref_${m}_/g" > "$OUT/ref/$m/spu_recomp.c"
        sed "s/\b${m}_/hk_${m}_/g" "$src" > "$OUT/hk/$m/spu_recomp.c"
        for v in ref hk; do
            sed "s/\b${m}_/${v}_${m}_/g" "$ASC/src/spu/$m/spu_recomp.h" > "$OUT/$v/$m/spu_recomp.h"
            "$CC" -c "${FLAGS[@]}" "${pre[@]}" "${INCS[@]}" "$OUT/$v/$m/spu_recomp.c" -o "$OUT/${v}_$m${1:+_neg}.o"
            objs+=("$OUT/${v}_$m${1:+_neg}.o")
        done
    done
    "$CC" -c "${FLAGS[@]}" "${INCS[@]}" "$HERE/test_edge5.c" -o "$OUT/test_edge5.o"
    "$CC" "$OUT/test_edge5.o" "${objs[@]}" -o "$2" -lm
}
build "" "$OUT/test_edge5"
${PIN:-} "$OUT/test_edge5" "$OUT/img" "${1:-3000}" "${2:-ABC}"
if [ -n "${NEG:-}" ]; then
    # broken copies: each must make the test fail
    G="$ASC/host/spu/edge_gowa"
    n=0
    while IFS='|' read -r file from to plug what; do
        n=$((n + 1))
        NEGD="$OUT/neg$n"; rm -rf "$NEGD"; mkdir -p "$NEGD/edge_gowa"; cp "$G"/*.h "$NEGD/edge_gowa/"
        python3 - "$NEGD/edge_gowa/$file" "$from" "$to" <<'EOF'
import sys
p, a, b = sys.argv[1:4]
t = open(p).read()
if t.count(a) < 1: sys.exit(f"broken copy: {a!r} not in {p}")
open(p, "w").write(t.replace(a, b, 1))
EOF
        build "$NEGD" "$OUT/test_edge5_neg$n"
        if ${PIN:-} "$OUT/test_edge5_neg$n" "$OUT/img" ${NEGN:-4000} "$plug" > "$OUT/neg$n.log"; then
            echo "broken copy $n ($what): NOT caught"; exit 1
        fi
        echo "broken copy $n ($what): caught -- $(grep -c differs "$OUT/neg$n.log") differences reported, first: $(grep -m1 differs "$OUT/neg$n.log" | sed 's/^ *//')"
    done <<'EOF'
edge5_pl74e6.h|e5_cuflt(e5_shuf_b(&K.c63b, b), -16)|e5_cuflt(e5_shuf_b(&K.c63b, b), -15)|A|0x74E6F0: the second colour scaled by 2^-15
edge5_pl74e6.h|e5_g(ctx, 55), 0)|e5_g(ctx, 54), 0)|A|0x74E6F0: pass 0, vector 1 vertex A with vertex B's table entry
edge5_pl74e6.h|E5A_W(53, e5_lo(u2));|E5A_W(53, e5_lo(u1));|A|0x74E6F0: the last pass gets vector 1's c for vector 2
edge5_pl7541.h|e5_st(ls, cA + o, E5B_H(k0));|e5_st(ls, cA + o + 16u, E5B_H(k0));|B|0x7541C0: a colour stored 16 bytes off
EOF
fi
