"""fight-tr.py <secs> "<A cmds>" "<B cmds>" [seed] [trace ms]: the scripted fight (fight.py's inputs) while A and B take turns (A B B A ...); each turn is one
short frame timeline (lab "trace"). At the 60 fps cap an average says little: this prints, a side, the frame, the share of frames over 17.2 ms, the longest
tenth, SPU ms, main's own work and waits, the walker's parks. Paired differences B - A with their error."""
import importlib.util,time,random,sys,threading,re,io,os,statistics as st
P = os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")).replace("\\", "/")
def mod(n,p): s=importlib.util.spec_from_file_location(n,P+p); m=importlib.util.module_from_spec(s); s.loader.exec_module(m); return m
gr=mod("gr","/scripts/ps5/gowa-remote.py"); tg=mod("tg","/scripts/ps5/tags.py")
src=open(P+"/scripts/ps5/fight.py").read(); a=src.index("SQ,TR"); b=src.index("rows=[]")
secs=float(sys.argv[1]); C=sys.argv[2:4]; random.seed(sys.argv[4] if len(sys.argv)>4 else "1"); ms=int(sys.argv[5]) if len(sys.argv)>5 else 900
exec(src[a:b]); stop=False
def play():
    while not stop:
        try:
            if waiting()<4:
                for m in combo(): put(m)
        except OSError: pass
        time.sleep(.12)
def look(k):
    for x in C[k].split(";"):
        if x.strip(): gr.lab(x.strip())
    time.sleep(.35); gr.lab("trace %d"%ms); B=io.BytesIO()
    with gr.ftp() as h: h.retrbinary("RETR /data/GOWA/trace.bin",B.write)
    ev=tg.load(B.getvalue()); fl=sorted(e[0] for e in ev if e[3]==4)
    if len(fl)<10: return None
    F=[(y-x)/1000 for x,y in zip(fl,fl[1:])]; n=len(F); A,Z=fl[0],fl[-1]
    s=lambda q: sum(min(e[1],Z)-max(e[0],A) for e in ev if e[1]>A and e[0]<Z and q(e))/1000/n
    sl=s(lambda e:e[3]==5 and e[2]==141); w=s(lambda e:e[3]==2); F.sort()
    return dict(frame=sum(F)/n,over=100*sum(f>17.2 for f in F)/n,p90=F[int(n*.9)],spu=s(lambda e:e[3]==1),own=sum(F)/n-sl-w,sleep=sl,waits=w,park=s(lambda e:e[3]==3),edge=s(lambda e:e[3]==1 and (e[2]&255) in (15,16,17)))
if __name__=="__main__":
    t=threading.Thread(target=play,daemon=True); t.start(); t0=time.time(); R=[]; i=0
    while time.time()-t0<secs:
        o=(0,1) if i%2==0 else (1,0); r={}
        for k in o:
            try: r[k]=look(k)
            except Exception as e: r[k]=None; print("  (a look failed: %s)"%e)
        if r.get(0) and r.get(1): R.append((r[0],r[1]))
        i+=1
    stop=True
    for x in C[1].split(";"):
        if x.strip(): gr.lab(x.strip())
    print("%d pairs   A: %s   B: %s"%(len(R),C[0],C[1]))
    for k in R[0][0]:
        d=[b[k]-a[k] for a,b in R]; e=st.stdev(d)/len(d)**.5 if len(d)>1 else 0
        print("  %-6s A %6.2f  B %6.2f  B-A %+6.2f (error %.2f)"%(k,st.mean(a[k] for a,b in R),st.mean(b[k] for a,b in R),st.mean(d),e))
