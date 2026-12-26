"""long-walk.py <tag> <x,y,seconds> ...: long left-stick pushes (0-255, 128 = centre), fps/spu/rsx/draws every 5 s, a picture at the
end (logs/shots). The game must run with PAD_FILE=/data/GOWA/pad.txt and PS3_PAD_NO_HOST=1 (gowa-remote.py bench --env)."""
import importlib.util,io,time,subprocess,glob,os,sys
P = os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")).replace("\\", "/"); s=importlib.util.spec_from_file_location("gr",P+"/scripts/ps5/gowa-remote.py"); gr=importlib.util.module_from_spec(s); s.loader.exec_module(gr)
from PIL import Image
def put(t):
    f=gr.ftp(); f.storbinary("STOR /data/GOWA/pad.txt",io.BytesIO(t.encode())); f.close()
out=[]
for a in sys.argv[2:]:
    x,y,n=map(int,a.split(",")); put("0x0000 %d %d %d 128 128\n"%(n*58,x,y)); t=time.time()
    while time.time()-t<n:
        time.sleep(min(5,max(.1,n-(time.time()-t)))); w=gr.stats_window(); out.append(w[:4]); print("push %d,%d"%(x,y),w[:4],flush=True)
subprocess.run(["py","-3","scripts/gowa-lab.py",__import__("os").environ["GOWA_PS5_HOST"],"shot"],cwd=P,capture_output=True)
f=max(glob.glob(P+"/logs/shots/*_screen.png"),key=os.path.getmtime); Image.open(f).convert("RGB").resize((1120,630),Image.LANCZOS).save(P+"/logs/shots/walk_%s.png"%sys.argv[1]); print(os.path.basename(f))
