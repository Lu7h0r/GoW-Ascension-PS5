# every shader request of the whole game (render scale above 100): pixel texts as keys.py, vertex texts "compact precise"
import sys,os,pickle,struct,ctypes as C,collections,re,glob
sys.path.insert(0,os.path.expanduser('~/gowa-build/shaderpack-work')); os.chdir(os.path.expanduser('~/gowa-build/shaderpack-work'))
from makereq import req,text,S,R,SA,FP,VP,X,MAGIC
import dec
out=sys.argv[1]; os.makedirs(out,exist_ok=True)
want=pickle.load(open('want.pkl','rb'))
FM=collections.defaultdict(set); NM=collections.defaultdict(set); VW=set()
for a,nm,name,hs,ids in R:
    m=re.match(r'^([0-9A-F]{8})_([0-9A-F]{8})$',name)
    if m: FM[m[1]].add(m[2])
    for i in ids:
        NM[S[i[1]]].add(m[1] if m else '')
        VW.add(i[0])
have={os.path.basename(f)[:16] for f in glob.glob('src/*.req')}
n=collections.Counter(); keys=set()
def put(k,b,kind):
    ks='%016x'%k
    if k in keys: return
    keys.add(k); n[kind]+=1
    if ks in have: n[kind+' in the pack']+=1; return
    open(out+'/'+ks+'.req','wb').write(b)
for x in sorted(want):
    v=[('play',{})]
    if any(i==0x2d for i,u in SA[x] or ()): v.append(('360',dict(win=0x1168)))
    if any('C0EFD9EB' not in FM[q] for q in NM[x]): v.append(('alpha',dict(alpha=0x204)))
    for nm,kw in v:
        t=text(x,**kw)
        if t: k,b=req(t); put(k,b,nm)
        else: n['no text']+=1
class AN(C.Structure): _fields_=[('mask',C.c_uint32),('exact',C.c_int)]
dec.L.rsx_vp_analyze_inputs.argtypes=[C.c_char_p,C.c_uint32,C.POINTER(AN)]
X.vs_precise.restype=C.c_void_p; X.vs_precise.argtypes=[C.c_char_p,C.c_uint32]
for h,v in VP.items():
    le=struct.pack('<%dI'%(len(v)//4),*struct.unpack('>%dI'%(len(v)//4),v)); a=AN(); dec.L.rsx_vp_analyze_inputs(le,len(le),C.byref(a))
    t=dec.vp_hlsl(le,a.mask)
    p=t and X.vs_precise(t.encode('latin1'),len(t))
    if not p: n['no vertex text']+=1; continue
    s=C.string_at(p); X.regs_free(p)
    body=struct.pack('<9I',1,8192,0,0,6,4,0,len(s),3)+b'vs_5_0'+b'main'+s+b'xvs'
    k=X.fnv(body,len(body),0); put(k,struct.pack('<IIQQ',MAGIC,len(body),k,X.fnv(body,len(body),1))+body,'vertex')
print(dict(n),'distinct',len(keys),'files',len(os.listdir(out)))
