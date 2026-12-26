"""job-ab.py <pairs> "<name>|<A cmds>|<B cmds>|<tag hex,...>" ...: SPU ms a frame of the jobs with these tags (and of all) with A and B taking turns, from
short timelines (lab "trace 250"); a steady scene and a held placement. Example: job-ab.py 3 "RenderJobs|edge disable RJ/C228|edge enable RJ/C228|d2" """
import os
import sys,importlib.util,time,io,ftplib,statistics as st
P = os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")).replace("\\", "/"); f=lambda n,p:(lambda s:(lambda m:(s.loader.exec_module(m),m)[1])(importlib.util.module_from_spec(s)))(importlib.util.spec_from_file_location(n,P+p))
gr=f("gr","/scripts/ps5/gowa-remote.py"); tg=f("tg","/scripts/ps5/tags.py")
def one(c):
    for x in c.split(";"):
        if x.strip(): gr.lab(x.strip())
    time.sleep(.25)
    for k in range(3):
        gr.lab("trace 250"); b=io.BytesIO()
        with gr.ftp() as h: h.retrbinary("RETR /data/GOWA/trace.bin",b.write)
        r=tg.cost(b.getvalue())
        if r: return r[0]
n=int(sys.argv[1])
for a in sys.argv[2:]:
    name,A,B,tags=a.split("|"); T=[int(t,16) for t in tags.split(",") if t]; R=[[],[]]
    for i in range(n):
        for k in ((0,1) if i%2==0 else (1,0)):
            r=one((A,B)[k]); R[k].append((sum(v for j,v in r.items() if j[0]=="j" and int(j[1:])>>8 in T),r["_spu"],r["_spu03"]/4,r["_frame"],r["_wait4"]+r["_wait5"],r["_park"]))
    one(B); m=lambda k,i: st.mean(x[i] for x in R[k])
    print("%-12s job %5.2f -> %5.2f ms | all SPU %5.1f -> %5.1f | SPU 0-3 each %5.2f -> %5.2f | frame %5.2f -> %5.2f | main waits %4.2f -> %4.2f | park %4.2f -> %4.2f"%((name,)+tuple(m(k,i) for i in range(6) for k in (0,1))),flush=True)
