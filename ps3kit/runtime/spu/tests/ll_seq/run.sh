#!/usr/bin/env bash
# The lock-line paths (SPU_LL_SEQ) in about a minute: run.sh [work dir]   (build_ll.sh, mutants_ll.sh, run_ps3kit_tests.sh: the longer ones)
set -e
T="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; W="${1:-${TMPDIR:-/tmp}/ll-seq-test}"; mkdir -p "$W"
bash "$T/build_ll.sh" "$(cd "$T/../../../.." && pwd)" "$W/seq" "$T/test_ll_seq.c"
export SPU_COH_DENSE=1 SPU_LL_STRIPE=1; rc=0
for a in "diff 200000 1 2 3" "stress 8 1" "stress 8 2 switch" "event 300000 1" "dekker 1000000"; do "$W/seq" $a 2>&1 | grep -E "PASS|FAIL" || rc=1; done
SPU_LL_SEQ=0 "$W/seq" stress 5 1 2>&1 | grep -E "PASS|FAIL" || rc=1
exit $rc
