#!/usr/bin/env bash
# GeneralJob's command lists (../gj_vm.h: GJ/D46C) and MeshProc's work on a mesh (../mp_mesh.h: MP/4A18) against the lifted
# code, in the modules as shipped with their hooks (tools/edge_hooks.py apply src/spu).
#   bash host/spu/edge_gowa/tests/run_gj.sh <folder of the states: cap_35.bin ... cap_116.bin> [scale]
# Scale 1: the captured states with their times, 40,000 variations of each, half of GeneralJob's with every run of float
# operations done again (about a minute, 2 processes), and spu_region.h's float operations against the scalar references.
# REGEN=1 first makes ../gj_ops_gen.h and ../mp_mesh_gen.h again and compares.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; ASC="$(cd "$HERE/../../../.." && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
S="$1"; K="${2:-1}"; G=jobmod_759dedc8269b_e9DA8; M=jobmod_c182d6c5c49d_e0030
if [ -n "${REGEN:-}" ]; then
  R=5BA0,5C08,6300,60A8,5DB8,5ED8,63F8,6628,6DC0,7000,AC80,AE90,5AC0,7540,7840,96B0,9838,9AD8,C948,BB00,BE20,BBE0,BCD8,C560,B240,9F80,4980,DBD8,7F18,6B18,CE28,7240
  python3 "$ASC/tools/spu_region.py" "$S/cap_43.bin" $R gj --lqa --consts DF00-E850 --args 3,4 --left 3F800000 --batch --out "" | cmp - "$HERE/../gj_ops_gen.h"
  python3 "$ASC/tools/spu_region.py" "$S/cap_97.bin" 4A18 mp --lqa --consts 7500-7600 --batch --out "" | cmp - "$HERE/../mp_mesh_gen.h"
  echo "the two generated headers come out the same"
fi
# copies of the lifted sources that tell the test of every direct call: a called function's registers are leftovers but for its arguments
for m in $G $M; do mkdir -p "$OUT/$m"; cp "$ASC/src/spu/$m/spu_recomp.h" "$OUT/$m/"; done
sed "s/ctx->host_depth++; \(${G}_spu_func_[0-9A-F]*\)(ctx);/ctx->host_depth++; RP_CALL(ctx); \1(ctx);/; s/ctx->host_depth++; spu_indirect_branch(ctx); SPU_CALL_END/ctx->host_depth++; RP_CALL(ctx); spu_indirect_branch(ctx); SPU_CALL_END/" "$ASC/src/spu/$G/spu_recomp.c" > "$OUT/$G/spu_recomp.c"
sed "s/ctx->host_depth++; ${M}_spu_func_\([0-9A-F]*\)(ctx);/ctx->host_depth++; RP_CALL(ctx, 0x\1u); ${M}_spu_func_\1(ctx);/" "$ASC/src/spu/$M/spu_recomp.c" > "$OUT/$M/spu_recomp.c"
grep -q 'RP_CALL(ctx)' "$OUT/$G/spu_recomp.c"; grep -q 'RP_CALL(ctx, ' "$OUT/$M/spu_recomp.c"
cc() { local m=$1 t=$2 o=$3 h=$4; shift 4; RJ_MODSRC="$OUT/$m/spu_recomp.c" EXTRA="$*" bash "$HERE/rj_cc.sh" $m $t.c "$OUT/$o" $h; }
two() { "$@" & P=("${P[@]}" $!); [ ${#P[@]} -lt 2 ] || { for p in "${P[@]}"; do wait $p || rc=1; done; P=(); }; }
rc=0; P=()
two cc $G test_gj_lists test_gj_lists GJ/D46C;                   two cc $G test_gj_lists test_gj_far GJ/D46C -DRGN_FORCE=1
two env RJ_MODSRC="$ASC/src/spu/$G/spu_recomp.c" EXTRA=-DRJ_TIME bash "$HERE/rj_cc.sh" $G test_gj_lists.c "$OUT/test_gj_time" GJ/D46C
two cc $M test_mp_mesh test_mp_mesh MP/4A18
two env RJ_MODSRC="$ASC/src/spu/$M/spu_recomp.c" EXTRA=-DRJ_TIME bash "$HERE/rj_cc.sh" $M test_mp_mesh.c "$OUT/test_mp_time" MP/4A18
two bash "$HERE/rj_cc.sh" $M test_region_ops.c "$OUT/test_region_ops"
[ $rc = 0 ] || exit 1
"$OUT/test_region_ops" $((3 * K)) || rc=1
"$OUT/test_gj_lists" "$S" state || rc=1; "$OUT/test_gj_lists" "$S" own || rc=1; "$OUT/test_mp_mesh" "$S" state || rc=1
"$OUT/test_gj_time" "$S" time 40 | tail -1; "$OUT/test_mp_time" "$S" time 40 | tail -1
# (what the job's own assertions print about odd input goes away)
for i in 1 2; do
  COV="$HERE/../gj_ops_gen.h" two "$OUT/test_gj_lists" "$S" vary $((20000 * K)) $((2 * i - 1)) 2>/dev/null; COV="$HERE/../gj_ops_gen.h" two "$OUT/test_gj_far" "$S" vary $((20000 * K)) $((2 * i)) 2>/dev/null
done
for i in 1 2; do COV="$HERE/../mp_mesh_gen.h" two "$OUT/test_mp_mesh" "$S" vary $((20000 * K)) $i 2>/dev/null; done
exit $rc
