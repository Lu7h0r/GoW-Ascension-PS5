"""fight-ab.py <secs> "<A cmds>" "<B cmds>" [seed] [window s]: the scripted fight (fight.py's inputs) while A and B take turns, A/B B/A ...
Commands: the lab's, ";" between them. Prints fps, ms a frame, the paired difference with its error, main's own work and waits a frame.
Hold the placement first (lab: place f | place r). Example: fight-ab.py 60 "sw zphelp 0" "sw zphelp 3" """
import os
import importlib.util,sys,time,re,random,threading,statistics as st
P = os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")).replace("\\", "/"); s=importlib.util.spec_from_file_location("gr",P+"/scripts/ps5/gowa-remote.py"); gr=importlib.util.module_from_spec(s); s.loader.exec_module(gr)
secs=float(sys.argv[1]); C=sys.argv[2:4]; random.seed(sys.argv[4] if len(sys.argv)>4 else "1"); WIN=float(sys.argv[5]) if len(sys.argv)>5 else 1.5
src=open(P+"/scripts/ps5/fight.py").read(); i=src.index("SQ,TR,CI"); j=src.index("rows=[]"); exec(src[i:j])   # waiting, put, combo
stop=False
def player():
    while not stop:
        try:
            if waiting()<4:
                for m in combo(): put(m)
        except OSError: pass
        time.sleep(.12)
def one(k):
    for x in C[k].split(";"):
        if x.strip(): gr.lab(x.strip())
    time.sleep(.2); gr.lab("stats"); time.sleep(WIN); t=gr.lab("stats"); p=gr.lab("place")
    f=re.search(r"([\d.]+) game flips/s",t); d=re.findall(r"^\[occl\] window:.*?, (\d+) draws/frame",t,re.M)
    own,wait=(int(re.search(r"%s (\d+)%%"%w,p)[1]) for w in ("own work","waiting for jobs"))
    return (float(f[1]) if f else 0,own,wait,int(d[-1]) if d else 0)
th=threading.Thread(target=player); th.start(); t0=time.time(); R=[[],[]]; D=[]; O=[]; W=[]; k=0
try:
    while time.time()-t0<secs:
        o=(0,1) if k%2==0 else (1,0); k+=1; r={i:one(i) for i in o}
        if min(r[0][0],r[1][0])<15: continue
        ms=[1000/r[i][0] for i in (0,1)]; D.append(ms[1]-ms[0]); O.append(r[1][1]*ms[1]/100-r[0][1]*ms[0]/100); W.append(r[1][2]*ms[1]/100-r[0][2]*ms[0]/100)
        for i in (0,1): R[i].append(r[i])
finally: stop=True; th.join()
se=lambda v: st.stdev(v)/len(v)**.5 if len(v)>2 else 9
if D:
    for i in (0,1): print("%s %-42s %.1f fps (lowest %.1f), %d draws"%("AB"[i],C[i][:42],st.mean(x[0] for x in R[i]),min(x[0] for x in R[i]),st.mean(x[3] for x in R[i])))
    print("pairs %d: B-A frame %+.2f ms (median %+.2f, error %.2f); main's own %+.2f (%.2f); its waits %+.2f (%.2f)"%(len(D),st.mean(D),st.median(D),se(D),st.mean(O),se(O),st.mean(W),se(W)))
else: print("no pairs")
