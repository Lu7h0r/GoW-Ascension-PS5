#!/usr/bin/env bash
# flight.sh <out dir> <name> [NAME=VALUE ...]: chapter 22's opening, a scripted camera flight over the largest view known (3,900 draws a frame), without any
# input: the same pictures every time. The game's log and the frames' own lines go to <out dir>/<name>.log; flight-report.py compares them. FLIGHT_JOBS="<draws a frame> [seconds later]": also a
# job log from the first half second with that many on (flight-jobs.py).
cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; O=$1; N=$2; shift 2; mkdir -p "$O"
[ -n "$FLIGHT_JOBS" ] && py -3 scripts/ps5/flight-jobs.py "$O/$N" $FLIGHT_JOBS > "$O/$N-jl.txt" 2>&1 &
TOUR_NOPLAY=1 TOUR_ENV="LD_PERF_HALF=1 $*" bash scripts/ps5/chapter-tour.sh "$O/$N" 1 "${FLIGHT_SCENE:-22}" | tail -1 | cut -c1-120
sleep "${FLIGHT_SECS:-22}"; curl -s --max-time 60 ftp://$GOWA_PS5_HOST:2120/data/GOWA/logs/gowa.log -o "$O/$N.log"
sed -n '/starting shortcut/,$p' "$O/$N.log" | grep -aoE "^\[fps\] [0-9.]+|[0-9.]+us/draw, [0-9.]+ms walker/frame, [0-9]+ draws/frame" | paste -sd' ' | sed 's/\[fps\]/\n&/g' | sed -n '3,9p'
