"""fight.py <secs> [seed] [label]: fight by script (PAD_FILE): combos, rolls, blocks, X now and then (continues after a death);
prints fps/spu/rsx/draws each 5 s window. Input goes through the lab's pad command (v01.00)."""
import os
import importlib.util,time,random,sys,threading,re
P = os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")).replace("\\", "/"); s=importlib.util.spec_from_file_location("gr",P+"/scripts/ps5/gowa-remote.py"); gr=importlib.util.module_from_spec(s); s.loader.exec_module(gr)
secs=float(sys.argv[1]); random.seed(sys.argv[2] if len(sys.argv)>2 else "1"); lab=sys.argv[3] if len(sys.argv)>3 else "fight"
SQ,TR,CI,X,L1,R1=0x8000,0x1000,0x2000,0x4000,0x0400,0x0800
def waiting():
    m=re.search(r"pad: (-?\d+)",gr.lab("pad")); return int(m[1]) if m else 0
def put(m): gr.lab("pad "+" ".join(hex(v) if i==0 else str(v) for i,v in enumerate(m)))
def combo():
    r=random.random(); d=lambda: (random.choice([10,60,128,200,246]),random.choice([10,60,128,200,246]))
    x,y=d()
    if r<.35: return [(SQ,5,x,y)]*3+[(TR,5,x,y)]
    if r<.55: return [(TR,5,x,y)]*3
    if r<.70: return [(L1|TR,30,x,y)]
    if r<.80: return [(L1|SQ,30,x,y)]
    if r<.90: return [(0,6,128,128)+d()]
    if r<.95: return [(X,5,x,y)]
    return [(0,25,x,y)]
rows=[]; stop=False
def reader():
    while not stop:
        time.sleep(5)
        try: w=gr.stats_window(); rows.append(w[:4]); open(P+'/logs/ps5/fight-rows.txt','a').write('%s %d %s %s %s %s\n'%(lab,time.time()-t0,*w[:4])); print(f"{lab} t={time.time()-t0:4.0f} fps={w[0]} spu={w[1]} rsx={w[2]} draws={w[3]}",flush=True)
        except OSError as e: print("lab",e)
t0=time.time(); th=threading.Thread(target=reader,daemon=True); th.start(); n=bad=0; good=t0
# a refused connection (WinError 10048 after 33 minutes, 2026-12-25) is tried again; 60 s without one good answer ends the run
while time.time()-t0<secs:
    try:
        if waiting()<4:
            for m in combo(): put(m); n+=1
        good=time.time()
    except OSError as e:
        bad+=1; print("lab input:",e,flush=True)
        if time.time()-good>60: print("no answer from the console for 60 s: ending",flush=True); break
        time.sleep(2)
    time.sleep(.2)
stop=True; th.join(30)
r=[x for x in rows if x[0]]
if bad: print(f"{bad} lab connections failed")
if not r: sys.exit(f"== {lab}: no windows")
print(f"== {lab}: {len(r)} windows, {n} inputs, mean {sum(x[0] for x in r)/len(r):.1f} fps, lowest {min(x[0] for x in r):.1f}, spu {sum(x[1] for x in r)/len(r):.0f}%, rsx {sum(x[2] for x in r)/len(r):.0f}%")
