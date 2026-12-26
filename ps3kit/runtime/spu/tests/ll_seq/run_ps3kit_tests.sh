#!/usr/bin/env bash
# ps3kit's own harnesses, the tree before against the tree after: run_ps3kit_tests.sh <old ps3kit> <new ps3kit> <work dir>
T="$(cd "$(dirname "$0")" && pwd)"; O="$1"; N="$2"; W="$3"; CC="${CC:-$(command -v clang-22 || command -v clang)}"
for t in test_spu_lockline_peer test_spu_mfc_slots test_spu_mfc_shared_lookup test_spu_sdcrz; do for k in old new; do
  [ $k = old ] && K="$O" || K="$N"
  "$T/build_ll.sh" "$K" "$W/pt" "$K/runtime/spu/tests/$t.c" 2>/dev/null || { echo "$t [$k]: does not build"; continue; }
  for m in "1 1" "1 0" "0 1"; do set -- $m
    [ $k = old ] && [ "$m" = "1 0" ] && continue
    echo "$t [$k] STRIPE=$1 SEQ=$2: $(SPU_COH_DENSE=1 SPU_LL_STRIPE=$1 SPU_LL_SEQ=$2 timeout 60 "$W/pt" 2>&1 | grep -iE 'passed|failed|PASS|FAIL' | tail -n 1 | cut -c1-110)"
  done; done; done
for k in old new; do [ $k = old ] && K="$O" || K="$N"
  "$CC" -std=gnu17 -O2 -march=znver2 -w -D_GNU_SOURCE -I "$K/include" -I "$K/runtime/spu" -I "$K/runtime/platform" -include "$K/runtime/platform/ps3_declspec.h" -o "$W/pt" "$K/runtime/spu/tests/test_spu_coherency.c" -lpthread || continue
  for m in "1 1" "1 0" "0 1"; do set -- $m
    echo "test_spu_coherency [$k] STRIPE=$1 SEQ=$2: $(SPU_COH_DENSE=1 SPU_LL_STRIPE=$1 SPU_LL_SEQ=$2 timeout 60 "$W/pt" 2>&1 | tail -n 1)"; done; done
