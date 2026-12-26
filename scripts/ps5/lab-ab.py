"""lab-ab.py <secs> "<A cmds>" "<B cmds>" : A/B/B/A ... about 1.2 s each; mean of the paired differences with its error. Example: "sw frun 0" "sw frun 1"; hold the placement first (lab: place f | place r)"""
import os
import importlib.util,sys,time,re,statistics as st
P = os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")).replace("\\", "/"); s=importlib.util.spec_from_file_location("gr",P+"/scripts/ps5/gowa-remote.py"); gr=importlib.util.module_from_spec(s); s.loader.exec_module(gr)
secs=float(sys.argv[1]); C=sys.argv[2:4]; t0=time.time(); D=[]; O=[]; A=[[],[]]; k=0
def one(i):
    for x in C[i].split(";"): gr.lab(x)
    time.sleep(.15)
    f=float(re.search(r"([\d.]+) game flips/s",gr.lab("stats"))[1]); p=gr.lab("place")
    own=int(re.search(r"own work (\d+)%",p)[1]); return f,own*10./f if f else 0   # ms of own work a frame
while time.time()-t0<secs:
    o=(0,1) if k%2==0 else (1,0); r={i:one(i) for i in o}; k+=1
    if min(r[0][0],r[1][0])<5: continue
    D.append(1000/r[1][0]-1000/r[0][0]); O.append(r[1][1]-r[0][1]); A[0].append(r[0][0]); A[1].append(r[1][0])
se=lambda v: st.stdev(v)/len(v)**.5 if len(v)>2 else 9
print("pairs %d: A %.1f fps, B %.1f fps; B-A frame %+.2f ms (median %+.2f, error %.2f), main own %+.2f ms (error %.2f)"%(len(D),st.mean(A[0]),st.mean(A[1]),st.mean(D),st.median(D),se(D),st.mean(O),se(O)))
