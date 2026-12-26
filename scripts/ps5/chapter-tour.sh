#!/usr/bin/env bash
# chapter-tour.sh <out dir> <secs> <chapter> [chapter ...]: starts each chapter (1-30; "s<n>" = shortcut n of the title's list) from
# New Game with GOWA_START_SHORTCUT, plays it with scripted input and prints fps, draws, where the shaders came from and the long
# frames. The title autosaves: every start gets its own empty save folder (/data/GOWA/bench-fresh-saves-<chapter>-<time>), never the
# user's; fresh-clean.py deletes them.
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; O=$1; S=$2; shift 2; mkdir -p "$O"
for c in "$@"; do
  case $c in s*) n=${c#s};; *) n=$((c-1));; esac
  echo "=== $c (shortcut $n) $(date +%T)"
  SV=/data/GOWA/bench-fresh-saves-$c-$(date +%H%M%S); py -3 - "$SV" <<'P'
# the folder gets benchnew's system data only (no profile): a really empty one opens the title's "Welcome" page, where X never reaches New Game
import ftplib,io,sys
f=ftplib.FTP(); f.connect(__import__('os').environ['GOWA_PS5_HOST'],2120,30); f.login(); D='BCUS98232-SYSDATA'; a='/data/GOWA/benchnew/'+D; b=sys.argv[1]
f.mkd(b); f.mkd(b+'/'+D); L=[]; f.retrlines('LIST '+a,L.append)
for n in [l.split(None,8)[8] for l in L if l[0]!='d']:
    x=io.BytesIO(); f.retrbinary('RETR %s/%s'%(a,n),x.write); x.seek(0); f.storbinary('STOR %s/%s/%s'%(b,D,n),x)
P
  bash scripts/ps5/boot-to.sh $SV 700 "ch$c" GOWA_START_SHORTCUT=$n $TOUR_ENV | cut -c1-200
  curl -s --max-time 60 ftp://$GOWA_PS5_HOST:2120/data/GOWA/logs/gowa.log -o "$O/ch$c.log"
  grep -aq "\[start-shortcut\]" "$O/ch$c.log" || { echo "  NOT STARTED: New Game was never reached"; timeout 20 py -3 scripts/gowa-lab.py "$GOWA_PS5_HOST" shot > /dev/null 2>&1; continue; }
  [ -n "$TOUR_NOPLAY" ] && { grep -a "start-shortcut" "$O/ch$c.log" | tail -1 | cut -c1-160; continue; }   # chapter-look.sh plays it itself
  timeout $((S+60)) py -3 scripts/ps5/fight.py "$S" 7 "ch$c" > "$O/ch$c-play.txt" 2>&1
  timeout 20 py -3 scripts/gowa-lab.py "$GOWA_PS5_HOST" shot > /dev/null 2>&1
  curl -s --max-time 60 ftp://$GOWA_PS5_HOST:2120/data/GOWA/logs/gowa.log -o "$O/ch$c.log"
  grep -a "start-shortcut" "$O/ch$c.log" | tail -2 | cut -c1-160
  py -3 - "$O/ch$c-play.txt" <<'P'
import re,sys
r=[(float(a),int(b),int(c),int(d)) for a,b,c,d in re.findall(r'fps=([\d.]+) spu=(\d+) rsx=(\d+) draws=(\d+)',open(sys.argv[1]).read())]
if r:
    f=sorted(x[0] for x in r); n=len(f); print('  %d windows: fps mean %.1f, lowest %.1f; draws mean %d, most %d; spu %d%%, draw thread %d%%'%(n,sum(f)/n,f[0],sum(x[3] for x in r)/n,max(x[3] for x in r),sum(x[1] for x in r)/n,sum(x[2] for x in r)/n))
P
  py -3 scripts/ps5/fresh-report.py "$O/ch$c.log" | tail -2
done
