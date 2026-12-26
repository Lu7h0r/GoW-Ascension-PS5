#!/usr/bin/env bash
# run_rjobs.sh <folder of captured states: cap_<id>.bin of RenderJobs, ids in rjobs_common.h> [seeds] [trials]: RJ/C228 and
# RJ/14DEC (../rj_main.h) against the lifted code. test_rjobs: the whole of 0xC228 through its hook on the states as they
# are and on changed ones; test_rjobs_fn: every function of it on its own. Default 5 seeds of 4,000 runs and 12,000 calls:
# some 8 minutes, 2 processes. REGEN=1 first makes ../rj_main_gen.h again and compares. TIME=1: only the times.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; ASC="$(cd "$HERE/../../../.." && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
S="$1"; K="${2:-5}"; N="${3:-4000}"; M=jobmod_636f5313aac6_e10CF8; SRC="$ASC/src/spu/$M"; KIT="$(cd "$ASC/../ps3kit" && pwd)"
if [ -n "${REGEN:-}" ]; then      # the switch at 0x5AB0 has its table of 99 relative words behind it
  T="$(python3 -c 'import struct, sys; ls = open(sys.argv[1], "rb").read()[2048:2048 + 262144]; print(",".join("%X" % ((struct.unpack_from(">I", ls, 0x5AB4 + 4 * i)[0] + 0x5AB4) & 0x3FFFF) for i in range(99)))' "$S/cap_21.bin")"
  python3 "$ASC/tools/spu_region.py" "$S/cap_21.bin" C228 rjm --jump "5AB0=$T" --jump D5E0=D5F8,DA00,D970,D9B0 --tails --guess 41B8=52C8 --guess 14F5C=52C8 \
    --ext reg=3,4,126 --consts 17308-17560 | cmp - "$HERE/../rj_main_gen.h"
  echo "the generated header comes out the same"
fi
SN="$OUT/$M"; mkdir -p "$SN"; cp "$SRC/spu_recomp.h" "$SN/"
sed -E "s/^(void ${M}_spu_func_0*([0-9A-F]+)\(spu_context\* ctx\) \{)\$/\1 RJ_SNAP(ctx, 0x\2);/" "$SRC/spu_recomp.c" > "$SN/spu_recomp.c"
grep -q 'RJ_SNAP(ctx, 0xC228)' "$SN/spu_recomp.c"; grep -q '"RJ/C228"' "$SRC/spu_recomp.c" || { echo "RJ/C228: not in $M (tools/edge_hooks.py apply)" >&2; exit 2; }
cc() {   # <source of the module> <test> <out> [flags], as rj_cc.sh
  "${CC:-clang-22}" -std=gnu17 -O2 ${MARCH:--march=x86-64-v3} -msse4.1 -mfma -ffp-contract=off -frounding-math -w -fno-strict-aliasing \
    -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT -DEDGE_NATIVE_CHECK=1 "-DRJ_SRC=\"$1\"" "${@:4}" \
    -I"$HERE" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" \
    -I"$SN" -I"$ASC/host/spu" -include "$KIT/runtime/platform/ps3_declspec.h" "$HERE/$2" -o "$OUT/$3" -lm
}
cc "$SRC/spu_recomp.c" test_rjobs.c test_rjobs_time -DRJ_TIME & a=$!; cc "$SRC/spu_recomp.c" test_rjobs_fn.c test_rjobs_fn_time -DRJ_TIME & b=$!; wait $a; wait $b
if [ -z "${TIME:-}" ]; then
  cc "$SN/spu_recomp.c" test_rjobs.c test_rjobs -DCOV & a=$!; cc "$SN/spu_recomp.c" test_rjobs_fn.c test_rjobs_fn & b=$!; wait $a; wait $b
  rm -f "$OUT"/rjobs.cov*
  "$OUT/test_rjobs" "$S" clear 20000 1
  "$OUT/test_rjobs" "$S" states "$OUT/rjobs.cov" 2> /dev/null
  for k in $(seq 1 "$K"); do
    "$OUT/test_rjobs" "$S" vary "$N" "$k" "$OUT/rjobs.cov" & a=$!; "$OUT/test_rjobs_fn" "$S" $((3 * N)) "$k" 3 "$OUT/rjobs.cov2" & b=$!; wait $a; wait $b
  done
  cat "$OUT/rjobs.cov2" >> "$OUT/rjobs.cov"; python3 "$HERE/rj_cov.py" "$OUT/rjobs.cov" "$HERE/../rj_main_gen.h"
fi
"$OUT/test_rjobs_fn_time" "$S" time 300
"$OUT/test_rjobs_time" "$S" time 6 2> /dev/null
