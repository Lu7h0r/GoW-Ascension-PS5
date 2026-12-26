#!/usr/bin/env bash
# ab-boots-town.sh <out file: logs/ps5/v99/cmp2.txt is the one ab-boots-fit.py reads> <version> ... : boots of the town save in the order given; per second fps, draws a frame -> <out file>
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"
OUT=$1; shift; LAST=""
for v in "$@"; do
  if [ "$v" != "$LAST" ]; then bash scripts/ps5/deploy-verify.sh $v 2>&1 | grep -q "readback identical" || { echo "$v: readback FAILED"; LAST=""; continue; }; LAST=$v; fi
  MIN=900 timeout 90 bash scripts/ps5/bootlog.sh cmp2-$v /data/GOWA/benchsave 1 >/dev/null 2>&1
  py -3 - "$v" "$OUT" <<'P'
import importlib.util,sys,time,re,statistics as st
P="."; s=importlib.util.spec_from_file_location("gr",P+"/scripts/ps5/gowa-remote.py"); gr=importlib.util.module_from_spec(s); s.loader.exec_module(gr)
time.sleep(2); t0=time.time(); R=[]
while time.time()-t0<40:
    fps,spu,rsx,dr,raw=gr.stats_window(); f=float(re.search(r"([\d.]+) game flips/s",raw)[1])
    if f>5: R.append((f,dr or 0))
with open(sys.argv[2],"a") as o:
    for f,d in R: o.write("%s %s %.1f %d\n"%(sys.argv[1],time.strftime("%H%M%S",time.localtime(t0)),f,d))
F=[r[0] for r in R]; D=[r[1] for r in R]
print("%-11s %s mean %.1f median %.1f low %.1f  draws/frame %.0f (%d..%d)  n %d"%(sys.argv[1],time.strftime("%H:%M"),st.mean(F),st.median(F),min(F),st.mean(D),min(D),max(D),len(F)),flush=True)
P
done; echo cmp2done
