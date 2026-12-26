#!/usr/bin/env bash
# ab-boots-fight.sh <version> ...: the bull fight (benchsave3) in boots of the versions given, in that order: the same scripted inputs, one line a boot.
# (A build before v01.00 has no "pad" command in the lab: use out/ps5-v0100a, which is v00.99 with it.)
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; LAST=""; i=0
for v in "$@"; do i=$((i+1))
  if [ "$v" != "$LAST" ]; then bash scripts/ps5/deploy-verify.sh $v 2>&1 | grep -q "readback identical" || { echo "$v: readback FAILED"; LAST=""; continue; }; LAST=$v; fi
  bash scripts/ps5/boot-to.sh /data/GOWA/benchsave3 1000 fight-$i >/dev/null 2>&1
  echo "$v $(timeout 130 py -3 scripts/ps5/fight.py ${SECS:-95} $(( (i+1)/2 )) $v | tail -1)"
done; curl -s --max-time 15 ftp://$GOWA_PS5_HOST:2120/data/GOWA/ | grep crash.log; echo fightsdone
