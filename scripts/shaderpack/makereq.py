# Writes D3DCompile request files (<key>.req, as the game's shim saves them) for programs of the archives.
# usage: makereq.py check | makereq.py sample N OUTDIR | makereq.py all OUTDIR
import sys,os,struct,random,ctypes as C,pickle,glob,time
from exact import *
X.fnv.restype=C.c_uint64; X.fnv.argtypes=[C.c_char_p,C.c_uint32,C.c_int]
def req(src):
    s=src.encode('latin1'); body=struct.pack('<9I',1,0,0,0,6,4,0,len(s),3)+b'ps_5_0'+b'main'+s+b'xps'
    k=X.fnv(body,len(body),0); return k,struct.pack('<IIQQ',MAGIC,len(body),k,X.fnv(body,len(body),1))+body
one=[f for f in glob.glob(O+'src/*.req')]; h=open(one[0],'rb').read(24); MAGIC=struct.unpack_from('<I',h)[0]
if __name__=='__main__':
    if sys.argv[1]=='check':
        have=set(int(os.path.basename(f)[:16],16) for f in one); n=sum(req(s)[0] in have for s in ps.values()); print('keys computed here that name the pack file of the same text:',n,'of',len(ps))
        t=time.time(); xs=random.Random(1).sample(sorted(rep),500); ok=sum(req(text(x))[0]>0 for x in xs); print('%.2f ms a program to make the text and request in Python'%((time.time()-t)*2),ok)
    else:
        want=pickle.load(open('want.pkl','rb')); new=sorted(x for x in want if x not in inpack); out=sys.argv[-1]; os.makedirs(out+'/src',exist_ok=True)
        if sys.argv[1]=='sample': new=random.Random(7).sample(new,int(sys.argv[2]))
        bad=0
        for x in new:
            t=text(x)
            if not t: bad+=1; continue
            k,b=req(t); open('%s/src/%016x.req'%(out,k),'wb').write(b)
        print('written',len(new)-bad,'not translated',bad)
