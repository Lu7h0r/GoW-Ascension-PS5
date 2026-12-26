"""tags.py <trace.bin> ...: SPU ms a frame by workload/job, one column a file; the last rows: the frame, SPUs 0-3 busy, main's waits. tr <ms> [lab cmds]: takes one now (tags.tr)"""
import os
import sys,struct,collections,importlib.util,io,ftplib,time
P = os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")).replace("\\", "/")
def load(d):
    ev=[struct.unpack_from("<QIIHHI",d,i) for i in range(0,len(d)//24*24,24)]; return [(t,t+n,x,k,i,y) for t,n,x,k,i,y in ev]
_s=importlib.util.spec_from_file_location("trr",P+"/scripts/ps5/trace-report.py")
def cost(d):
    ev=load(d); fl=sorted(e[0] for e in ev if e[3]==4)
    if len(fl)<3: return None
    A,B=fl[0],fl[-1]; n=len(fl)-1; r=collections.Counter(); c=collections.Counter()
    for a,b,x,k,i,y in ev:
        if b<=A or a>=B: continue
        v=(min(b,B)-max(a,A))/1000/n
        if k==1: r["j%d"%x]+=v; c["j%d"%x]+=1; r["_spu"]+=v; r["_spu03"]+=v if i<4 else 0
        elif k==2: r["_wait%d"%i]+=v
        elif k==3: r["_park"]+=v
    r["_frame"]=(B-A)/1000/n; return r,c,n
if __name__=="__main__":
    R=[cost(open(f,"rb").read()) for f in sys.argv[1:]]; K=sorted({k for r in R if r for k in r[0]},key=lambda k:-max(r[0][k] for r in R if r))
    for k in K:
        if max(r[0][k] for r in R if r)>=.1: print("%-10s"%k+" ".join("%7.2f"%(r[0][k]) if r else "   -   " for r in R))
