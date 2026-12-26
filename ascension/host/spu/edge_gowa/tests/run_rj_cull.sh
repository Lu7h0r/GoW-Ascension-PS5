#!/usr/bin/env bash
# The render jobs' culling natives against the lifted code, each in its module as shipped:
#   R9/5CC8 (../rj9_cull.h: spheres), R12/6F88 and R12/5980 (../rj12_tiles.h: screen tiles, grid cells).
#   bash host/spu/edge_gowa/tests/run_rj_cull.sh <folder of states> [scale]    (scale 1 = about half a minute; JOBS: seeds, 2)
# The states come from the game's town: cap_2.bin, cap_3.bin and cap_4.bin in work/rj-cap/ of the build tree.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
D="$1"; K="${2:-1}"; R12=jobmod_c7742cdceab6_e8F70
bash "$HERE/rj_cc.sh" jobmod_78608e19aeca_e7B40 test_rj9_cull.c "$OUT/test_rj9_cull" R9/5CC8 & a=$!
bash "$HERE/rj_cc.sh" $R12 test_rj12_tiles.c "$OUT/test_rj12_tiles" R12/6F88 & b=$!
bash "$HERE/rj_cc.sh" $R12 test_rj12_cells.c "$OUT/test_rj12_cells" R12/5980 & c=$!
wait $a; wait $b; wait $c
rc=0; pids=()
for s in $(seq 1 "${JOBS:-2}"); do
  "$OUT/test_rj9_cull" "$D/cap_2.bin" $((100000 * K)) "$s" & pids+=($!)
  "$OUT/test_rj12_tiles" "$D/cap_3.bin" $((20000 * K)) "$s" & pids+=($!)
  "$OUT/test_rj12_cells" "$D/cap_4.bin" $((80000 * K)) "$s" & pids+=($!)
done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
exit $rc
