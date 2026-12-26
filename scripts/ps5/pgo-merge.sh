#!/usr/bin/env bash
# The instrumented PS5 title's profiles (scripts/ps5/pgo-fetch.py) into one .profdata for GOWA_PGO=use builds. WSL:
#
#   bash scripts/ps5/pgo-merge.sh <folder with .profraw files | files...> [-o out.profdata]
#
# Each .profraw is one boot's last snapshot (gowa_pgo.c): all of them add up. A boot whose file is far longer
# than the others weighs that much more: merge with weights (llvm-profdata-22 merge -weighted-input=N,file) by hand
# if one session should count for more or less. Default output: ~/gowa-build/pgo/gowa-<date>.profdata; the summary
# and the hottest functions are printed (they must be the lifted PPU code's and the SPU code's, the main thread's
# func_* among them, not the boot's).
#
# Then the optimised build (its own build folder; ~1 h with JOBS=3):
#   source ~/ps5-build/env.sh
#   GOWA_PS5_EMUTLS=1 GOWA_PS5_BUILD=$HOME/gowa-build/build-ps5-pgo GOWA_PPU_WB=ON GOWA_PGO=use \
#     GOWA_PGO_PROFILE=<the .profdata> GOWA_VERSION=XX.YY bash scripts/ps5/build-gowa-ps5.sh
set -euo pipefail
OUT="$HOME/gowa-build/pgo/gowa-$(date +%Y%m%d-%H%M%S).profdata"
inputs=()
while [ $# -gt 0 ]; do
    case "$1" in
    -o) OUT="$2"; shift 2 ;;
    *) if [ -d "$1" ]; then
           while IFS= read -r f; do inputs+=("$f"); done < <(find "$1" -maxdepth 1 -name '*.profraw' | sort)
       else inputs+=("$1"); fi
       shift ;;
    esac
done
[ ${#inputs[@]} -gt 0 ] || { echo "usage: pgo-merge.sh <folder | .profraw files> [-o out.profdata]" >&2; exit 2; }
mkdir -p "$(dirname "$OUT")"
echo "merging ${#inputs[@]} profile(s):"
for f in "${inputs[@]}"; do echo "  $f ($(stat -c %s "$f") bytes)"; done
# --failure-mode=all: a truncated file stops the merge instead of being left out without a word
llvm-profdata-22 merge --failure-mode=all -o "$OUT" "${inputs[@]}"
echo "profile: $OUT ($(stat -c %s "$OUT") bytes)"
llvm-profdata-22 show --topn=25 "$OUT" | sed -n '1,40p'
echo
echo "next: GOWA_PGO=use GOWA_PGO_PROFILE=$OUT (scripts/ps5/build-gowa-ps5.sh, a build folder of its own)"
