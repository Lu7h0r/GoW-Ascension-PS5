#!/bin/bash
# Pulls a run's logs from the console into logs/<date-time>/ (Git Bash or WSL):
#   /data/GOWA/logs/gowa.log, gowa.prev.log   the game's log (this run, the one before)
#   /data/GOWA/crash.log, boot-trace.log      ps4-kit's crash report and boot trace
#
#   bash scripts/fetch-logs.sh <console ip> [port]
#
# crash.log addresses: llvm-symbolizer-21 --obj=~/gowa-build/oelf/vXX.YY.elf 0x... (WSL).
set -uo pipefail
HOST="${1:?console ip}"
PORT="${2:-2121}"
HERE="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$HERE/logs/$(date +%Y%m%d-%H%M%S)"
mkdir -p "$OUT"
# Git Bash: curl.exe is a Windows program, so the output path goes to it as a Windows path (with path
# conversion off, "/e/..." reached it as is and every download failed quietly)
OUTC="$OUT"
command -v cygpath >/dev/null 2>&1 && OUTC="$(cygpath -m "$OUT")"
for f in logs/gowa.log logs/gowa.prev.log crash.log boot-trace.log boot-trace-prev.log hang.log profile.log; do
    if curl -sS --max-time 60 --ignore-content-length -o "$OUTC/$(basename "$f")" "ftp://$HOST:$PORT/data/GOWA/$f" 2>/dev/null; then
        echo "$(stat -c %s "$OUT/$(basename "$f")") $f"
    else
        rm -f "$OUT/$(basename "$f")"
    fi
done
echo "-> $OUT"
