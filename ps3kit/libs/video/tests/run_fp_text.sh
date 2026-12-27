#!/usr/bin/env bash
# run_fp_text.sh [an older rsx_fp_decompiler.c [shader text files ...]]: builds and runs test_fp_text.c, once plain and once with the sanitizers. With an
# older file: its text functions (renamed old_...) against today's, byte for byte.
set -e
T=$(cd "$(dirname "$0")" && pwd); V=$(dirname "$T"); CC=${CC:-clang}; O=$(mktemp -d); trap 'rm -rf "$O"' EXIT; I="-I$V -I$V/../../include"; OLD=$1; shift || true
if [ -n "$OLD" ]; then
    sed -E 's/\brsx_fp_apply_(shader_window_scaled|unnorm_scale|srgb_output)\b/old_&/g' "$OLD" > "$O/old.c"; sed -nE '/^(int|u32) rsx_fp_apply_(shader_window_scaled|unnorm_scale|srgb_output)\(/,/;/p' "$V/rsx_fp_decompiler.h" | sed 's/rsx_fp_apply/old_&/' > "$O/old.h"
    sed -i '/^#include "rsx_fp_decompiler.h"/a #include "old.h"' "$O/old.c"
    $CC -O2 $I -I"$O" -w -c "$O/old.c" -o "$O/old.o"   # (the old one plain in both: only its answers are wanted)
    objcopy --keep-global-symbol=old_rsx_fp_apply_shader_window_scaled --keep-global-symbol=old_rsx_fp_apply_unnorm_scale --keep-global-symbol=old_rsx_fp_apply_srgb_output "$O/old.o"
    $CC -O2 $I -Wall -Wno-comment -DWITH_OLD "$T/test_fp_text.c" "$V/rsx_fp_decompiler.c" "$O/old.o" -o "$O/a" -lm
    $CC -O1 -g -fsanitize=address,undefined $I -w -DWITH_OLD "$T/test_fp_text.c" "$V/rsx_fp_decompiler.c" "$O/old.o" -o "$O/b" -lm
else $CC -O2 $I -Wall "$T/test_fp_text.c" -o "$O/a"; $CC -O1 -g -fsanitize=address,undefined $I -w "$T/test_fp_text.c" -o "$O/b"; fi
"$O/a" "$@" & p=$!; ok=1; "$O/b" "$@" > "$O/log" 2>&1 || { ok=0; tail -20 "$O/log"; }; wait $p || ok=0
[ $ok = 1 ] && echo "test_fp_text: OK (plain and with the sanitizers)" || { echo "test_fp_text: FAILED"; exit 1; }
