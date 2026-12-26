"""dip-trace.py <secs> <seed> <out dir> [fps limit] [max traces]: plays the fight (fight.py's inputs) and takes a frame timeline
(lab "trace") whenever the last 1.2 s ran under the limit; prints one line each: the frame, who waited for whom. Several boots' dips
say more than one average: most runs sit at the 60 fps cap."""
import importlib.util,time,random,sys,threading,re,io,os,struct,statistics as st
P = os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")).replace("\\", "/"); s=importlib.util.spec_from_file_location("gr",P+"/scripts/ps5/gowa-remote.py"); gr=importlib.util.module_from_spec(s); s.loader.exec_module(gr)
src=open(P+"/scripts/ps5/fight.py").read(); a=src.index("SQ,TR"); b=src.index("rows=[]")
secs=float(sys.argv[1]); random.seed(sys.argv[2]); out=sys.argv[3]; lim=float(sys.argv[4]) if len(sys.argv)>4 else 57; mx=int(sys.argv[5]) if len(sys.argv)>5 else 8
exec(src[a:b]); os.makedirs(out,exist_ok=True); stop=False
def play():
    while not stop:
        try:
            if waiting()<4:
                for m in combo(): put(m)
        except OSError: pass
        time.sleep(.12)
def frames():
    m=re.search(r"frames? (\d+)",gr.lab("frames")) if 0 else None
    return m
def summary(d):
    ev=[struct.unpack_from("<QIIHHI",d,i) for i in range(0,len(d)//24*24,24)]; ev=[(t,t+n,x,k,i) for t,n,x,k,i,_ in ev]
    fl=sorted(e[0] for e in ev if e[3]==4)
    if len(fl)<5: return "no frames"
    A,B=fl[0],fl[-1]; n=len(fl)-1; f=lambda c: sum(min(e[1],B)-max(e[0],A) for e in ev if e[1]>A and e[0]<B and c(e))/1000/n
    fr=[(y-x)/1000 for x,y in zip(fl,fl[1:])]; F=(B-A)/1000/n; w=[f(lambda e,k=k: e[3]==2 and e[4]==k) for k in (4,5)]; sl=f(lambda e:e[3]==5 and e[2]==141); oth=f(lambda e:e[3]==2 and e[4] not in (4,5))
    pk=f(lambda e:e[3]==3); ww=f(lambda e:e[3]==7); sp=f(lambda e:e[3]==1)/F/6*100
    return "%.2f ms (%.1f fps), %.0f%% over 17.2 | main own %.2f node %.2f end %.2f sleep %.2f other %.2f | walker busy %.2f park %.2f wait %.2f | spu %.0f%%"%(F,1000/F,100*sum(x>17.2 for x in fr)/n,F-sum(w)-sl-oth,w[0],w[1],sl,oth,F-pk-ww,pk,ww,sp)
th=threading.Thread(target=play); th.start(); t0=time.time(); k=0; lo=[]
try:
    while time.time()-t0<secs and k<mx:
        time.sleep(1.3)
        m=re.search(r"now: ([\d.]+) frames",gr.lab("stats")); v=float(m[1]) if m else 0; lo.append(v)
        if 5<v<lim:
            gr.lab("trace 1200"); q=io.BytesIO(); f=gr.ftp(); f.retrbinary("RETR /data/GOWA/trace.bin",q.write); f.close(); d=q.getvalue()
            open("%s/dip%s-%d.bin"%(out,sys.argv[2],k),"wb").write(d); k+=1; dr=re.search(r"([\d.]+) draws",gr.lab("stats")); print("t=%3.0f now %.1f: %s"%(time.time()-t0,v,summary(d)),flush=True)
finally: stop=True; th.join()
lo=[x for x in lo if x>5]; print("== seed %s: %d looks, mean %.1f, lowest %.1f, under 57: %d%%, %d traces"%(sys.argv[2],len(lo),st.mean(lo),min(lo),100*sum(x<57 for x in lo)/len(lo),k))
