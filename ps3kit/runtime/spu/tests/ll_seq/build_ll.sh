#!/usr/bin/env bash
# Builds a harness that #includes spu_channels.c against a ps3kit tree, as the PS5 build compiles the runtime.
#   build_ll.sh <ps3kit dir> <out> <harness.c> [extra cflags...]
set -e
K="$1"; OUT="$2"; H="$3"; shift 3
S="$K/runtime/spu"; T="$(cd "$(dirname "$0")" && pwd)"
CC="${CC:-$(command -v clang-22 || command -v clang)}"
"$CC" -std=gnu17 -O2 -march=znver2 -w -D_GNU_SOURCE -I "$K/include" -I "$S" -I "$K/runtime/platform" -I "$T" \
  -include "$K/runtime/platform/ps3_declspec.h" "$@" -o "$OUT" "$H" \
  "$S/spu_drain.c" "$S/spu_lockstep.c" "$S/spu_coherency.c" "$S/spu_workload.c" \
  "$S/spurs_policy.c" "$S/spurs_job.c" "$S/spu_tsp_weak.c" "$S/spu_vm_pagemap.c" \
  "$S/spurs_policy_blob_weak.c" "$S/spu_interp.c" "$S/spu_wtrace.c" "$T/harness_stubs.c" "$K/runtime/platform/win32_compat.c" -lpthread -lm
