#!/usr/bin/env bash
# RenJob11's natives (../rj11_batch.h: R11/B660, R11/8908) against the lifted code, in the module as shipped with its hooks.
#   bash host/spu/edge_gowa/tests/run_rj11.sh <states at 0xB708: cap_34.bin> [scale]
# Scale 1: the captured states with their times, 60,000 variations of them, 90,000 calls of the block's functions (about a
# minute and a half, 3 processes). REGEN=1 first makes ../rj11_batch_gen.h and ../rj11_tags_gen.h again and compares.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; ASC="$(cd "$HERE/../../../.." && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
S="$1"; K="${2:-1}"; M=jobmod_11086673f514_eC4E0
if [ -n "${REGEN:-}" ]; then
  A=(--jump 8AA0=8AC0,8AF0,8CF0,9650,9A68 --consts 10A00-11000)
  python3 "$ASC/tools/spu_region.py" "$S" B660 rj11b --ext 4678=3,4,5,6,7,8,9 --own 7A18 "${A[@]}" | cmp - "$HERE/../rj11_batch_gen.h"
  python3 "$ASC/tools/spu_region.py" "$S" 8908 rj11t "${A[@]}" | cmp - "$HERE/../rj11_tags_gen.h"
  echo "the two generated headers come out the same"
fi
SRC="$ASC/src/spu/$M"; SN="$OUT/$M"; mkdir -p "$SN"; cp "$SRC/spu_recomp.h" "$SN/"
sed -E "s/^(void ${M}_spu_func_0*([0-9A-F]+)\(spu_context\* ctx\) \{)\$/\1 RJ_SNAP(ctx, 0x\2);/" "$SRC/spu_recomp.c" > "$SN/spu_recomp.c"
grep -q 'RJ_SNAP(ctx, 0x8908)' "$SN/spu_recomp.c"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
bash "$HERE/rj_cc.sh" $M test_rj11_states.c "$OUT/test_rj11_states" R11/B660 & a=$!
bash "$HERE/rj_cc.sh" $M test_rj11_vary.c "$OUT/test_rj11_vary" R11/B660 & b=$!
fn() {   # as rj_cc.sh, of the source with the snapshots
  "${CC:-clang-22}" -std=gnu17 -O2 ${MARCH:--march=x86-64-v3} -msse4.1 -mfma -ffp-contract=off -frounding-math -w -fno-strict-aliasing \
    -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT -DEDGE_NATIVE_CHECK=1 "-DRJ_SRC=\"$SN/spu_recomp.c\"" "${@:2}" \
    -I"$HERE" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" \
    -I"$ASC/host/spu" -include "$KIT/runtime/platform/ps3_declspec.h" "$HERE/test_rj11_fn.c" -o "$1" -lm
}
fn "$OUT/test_rj11_fn" & c=$!
wait $a; wait $b; wait $c; fn "$OUT/test_rj11_fn_time" -DRJ_TIME
rc=0; "$OUT/test_rj11_states" "$S" 200 || rc=1; "$OUT/test_rj11_fn_time" "$S" time || rc=1
for t in "vary $((20000 * K))" "fn $((30000 * K))"; do
  set -- $t; pids=()
  for s in 1 2 3; do "$OUT/test_rj11_$1" "$S" "$2" "$s" 3 ${COV:+"$COV"} & pids+=($!); done
  for p in "${pids[@]}"; do wait "$p" || rc=1; done
done
exit $rc
