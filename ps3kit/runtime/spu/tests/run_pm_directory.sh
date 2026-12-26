#!/bin/bash
# run_pm_directory.sh: builds and runs test_pm_directory.c (plain, and with ThreadSanitizer) on the code cut out of spurs_policy.c
set -e; H=$(cd "$(dirname "$0")" && pwd); O=${O:-/tmp/pm_directory}; mkdir -p $O; CC=${CC:-clang-22}
awk '/^#define SPURS_PM_INSTANCES/{p=1} /^int spu_run_policy_module\(/{p=0} p' $H/../spurs_policy.c > $O/pm_directory_cut.inc
F="-std=gnu11 -D_GNU_SOURCE -Wall -Wno-unused-function -I$O -I$H/../../platform"; P=$H/../../platform/win32_compat.c
$CC -O2 -g $F $H/test_pm_directory.c $P -o $O/t -lpthread -lm
$CC -O1 -g -fsanitize=thread $F $H/test_pm_directory.c $P -o $O/ts -lpthread -lm
for m in 0 1 2; do $O/t $m ${MS:-3000}; done; for m in 1 2; do $O/t $m ${MS:-3000} 0; done
echo "without a retirer, short runs (what the fight does):"; $O/t 0 1000 2000 0; $O/t 1 1000 2000 0
for m in 1 2; do TSAN_OPTIONS="halt_on_error=0 exitcode=66" $O/ts $m ${MS:-3000} 2>&1 | tail -${TL:-12}; done
