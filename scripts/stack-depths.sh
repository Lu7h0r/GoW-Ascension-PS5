#!/bin/bash
# How deep each thread's host stack goes in the headless Linux build: every large anonymous mapping
# (the 256 MB PPU/SPU stacks) with its resident size, sampled every few seconds; the deepest per
# mapping at the end. Sizes the PS4's lazily committed stacks (the part committed up front).
#
#   bash ~/gowa/scripts/stack-depths.sh [seconds]
set -uo pipefail
SECS="${1:-120}"
B="$HOME/gowa-build"
ELF="$HOME/gowa-build/work/pristine/EBOOT.ELF"
mkdir -p "$B/run/hdd0"
cd "$B/run"
export PS3_HDD0_ROOT="$B/run/hdd0"
"$B/build-linux/AscensionRecomp" "$ELF" > run-stacks.log 2>&1 &
PID=$!
declare -A deepest
end=$((SECONDS + SECS))
while [ $SECONDS -lt $end ] && kill -0 $PID 2>/dev/null; do
    sleep 3
    # mapping start-end, then its Rss line; 60 MB or more and anonymous
    while read -r range size rss; do
        [ -n "$range" ] || continue
        if [ -z "${deepest[$range]:-}" ] || [ "$rss" -gt "${deepest[$range]}" ]; then
            deepest[$range]=$rss
        fi
    done < <(awk '
        /^[0-9a-f]+-[0-9a-f]+ / { split($1, a, "-"); range=$1; anon=(NF < 6);
                                  sz=(strtonum("0x" a[2]) - strtonum("0x" a[1])) / 1024 }
        /^Rss:/ { if (anon && sz >= 61440) print range, sz, $2 }' /proc/$PID/smaps 2>/dev/null)
done
kill $PID 2>/dev/null; wait $PID 2>/dev/null
echo "mappings >= 60 MB: ${#deepest[@]}"
for r in "${!deepest[@]}"; do echo "${deepest[$r]} KiB $r"; done | sort -n | tail -40
grep -c "host thread started" run-stacks.log | sed 's/^/PPU threads started: /'
