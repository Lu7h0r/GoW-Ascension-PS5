#!/usr/bin/env bash
# scene-ab.sh <out dir> <secs a pair> "<scene ...>" "<A>|<B>" ["<A>|<B>" ...]: starts each scene (chapter-tour.sh's names), stands still
# in it with the caps off and compares each pair of lab commands there (lab-ab.py). PLACE=f|r: the placement to hold (default: the title's own choice).
cd "$(dirname "$0")/../.."; O=$1; S=$2; SC=$3; shift 3; mkdir -p "$O"
lab() { timeout 12 py -3 scripts/gowa-lab.py $GOWA_PS5_HOST "$@"; }
for s in $SC; do
  TOUR_NOPLAY=1 bash scripts/ps5/chapter-tour.sh "$O" 1 $s > "$O/ab_$s.log" 2>&1
  lab cap 0 > /dev/null; lab sw vsync 0 > /dev/null; [ -n "$PLACE" ] && lab place $PLACE > /dev/null; sleep 5
  echo "== $s: $(lab place | tail -1 | grep -o 'SPUs.*' | cut -c1-120)"
  for p in "$@"; do printf '  %-52s ' "$p"; timeout $((S + 25)) py -3 scripts/ps5/lab-ab.py $S "${p%%|*}" "${p##*|}" | tail -1; lab $(echo "${p%%|*}") > /dev/null; done
done
