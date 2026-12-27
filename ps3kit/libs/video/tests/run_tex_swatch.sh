#!/usr/bin/env bash
# run_tex_swatch.sh [seconds]: builds and runs test_tex_swatch.c against the real rsx_tex_swatch.h, the hash of rsx_live_draw.c and the block copy
# of cellGcmSys.c (cut out of the sources), three runs at once, one with the sanitizers. Needs an x86-64 with AVX2.
set -e
T=$(cd "$(dirname "$0")" && pwd); V=$(dirname "$T"); S=${1:-20}; CC=${CC:-clang}; O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
sed -n '/^#define LD_TH2_M 0x/,/^volatile long long g_ld_tex_hash_skipped/p' "$V/rsx_live_draw.c" | sed '$d' > "$O/hash.inc"
sed -n '/^__attribute__((target("avx2"))) static void gcm_copy_block_nt/,/^}/p' "$V/cellGcmSys.c" > "$O/copy.inc"
$CC -O2 -mavx2 -Wall -Wno-unused-function -I"$V" -I"$O" -o "$O/a" "$T/test_tex_swatch.c" -lpthread
$CC -O1 -g -mavx2 -fsanitize=address,undefined -w -I"$V" -I"$O" -o "$O/b" "$T/test_tex_swatch.c" -lpthread
"$O/a" "$S" 1 > "$O/1" 2>&1 & p1=$!; "$O/a" "$S" 2 > "$O/2" 2>&1 & p2=$!; "$O/b" "$S" 3 > "$O/3" 2>&1 & p3=$!
bad=0; for p in $p1 $p2 $p3; do wait $p || bad=1; done
grep -hvE "^\[tex-" "$O/1" "$O/2" "$O/3"; [ $bad = 0 ] && echo "test_tex_swatch: OK" || { echo "test_tex_swatch: FAILED"; exit 1; }
