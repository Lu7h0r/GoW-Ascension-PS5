#!/usr/bin/env bash
# Builds and runs the noise cell's test on this PC (WSL), with the module's float defines: ../nz_cell.h against the lifted
# pixel loop 0x63B4 and noise 0x4930 copied out of the lift (gen_ref_nz_cell.py, gen_ref_nz.py).
#   bash host/spu/edge_gowa/tests/run_nz_cell.sh <states.bin> [trials]      (default 20000; JOBS=n: n seeds at once)
#   TIME=1 taskset -c 2 bash .../run_nz_cell.sh <states.bin>                 ns a cell (TIME=2: the rows made each time)
# The states come from the game (cells saved at 0x63B4's entry); the ones used are in work/nz-cell/ of the build tree.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge-test"
mkdir -p "$OUT"
SRC="$ASC/src/spu/jobmod_0be5cb89a80c_e41E8/spu_recomp.c"
python3 "$HERE/gen_ref_nz.py" "$SRC" "$OUT/ref_nz.inc"
python3 "$HERE/gen_ref_nz_cell.py" "$SRC" "$OUT/ref_nz_cell.inc"
CC="${CC:-clang-22}"
FLAGS=(-std=gnu17 -O2 ${MARCH:--march=x86-64-v3} -msse4.1 -mfma -ffp-contract=off -frounding-math -w ${EXTRA:-}
       -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT
       -I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu"
       -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu"
       -include "$KIT/runtime/platform/ps3_declspec.h")
"$CC" "${FLAGS[@]}" "$HERE/test_nz_cell.c" -o "$OUT/test_nz_cell" -lm
ST="$1"
if [ -n "${TIME:-}" ]; then "$OUT/test_nz_cell" "$ST"; exit 0; fi
N="${2:-20000}"
pids=()
for s in $(seq 1 "${JOBS:-1}"); do "$OUT/test_nz_cell" "$ST" "$N" "$s" > "$OUT/cell.$s.log" 2>&1 & pids+=($!); done
rc=0
for p in "${pids[@]}"; do wait "$p" || rc=1; done
cat "$OUT"/cell.*.log
rm -f "$OUT"/cell.*.log
exit $rc
