# Exact shader texts made from the archives alone, looked up in the pack (a text that is found needs no compile on the console).
import pickle,re,collections,ctypes as C,sys,os
import dec
from canon import canon
O=os.path.expanduser('~/gowa-build/shaderpack-work/'); X=C.CDLL(O+'libregs.so'); X.regs_text.restype=C.c_void_p; X.regs_text.argtypes=[C.c_char_p,C.c_uint32]; X.regs_free.argtypes=[C.c_void_p]
L=dec.L
R,VP,FP,M=pickle.load(open('sp.pkl','rb')); S,rep,ctl,canS,VB,inpack,vinpack,pm,vm=pickle.load(open('canon.pkl','rb')); ps,vs=pickle.load(open('texts.pkl','rb'))
SA={}
for a,nm,name,hs,ids in R:
    for i in ids:
        if S[i[1]] in SA: continue
        d={}   # one id a unit: 0x66..0x6a are general entries, a specific id of the same unit counts
        for q,u in i[6] or (): d[u]=q if u not in d or 0x66<=d[u]<=0x6a else d[u]
        SA[S[i[1]]]=tuple((q,u) for u,q in d.items())
CUBE={0x16,0x17}
VOL={0x2c}
GAMMA={0,2,3,4,0xb,0xc,0x11,0x12,0x13,0x16,0x1e,0x1f,0x24,0x2e,0x2f,0x30,0x33,0x48,0x54,0x67,0x68,0x69,0x6a,0xa5}
def text(x,srgb=True,win=0x12D0,scaled=True,gam=GAMMA,cube=CUBE,volume=0,alpha=None,mask=(1280,720)):
    f=FP[rep[x]]; c=ctl[x]; us=dec.units(f); t=SA[x] or ()
    cm=sum(1<<u for i,u in t if u<16 and i in cube); g=[0]*16
    for i,u in t:
        if u<16 and i in gam and us>>u&1: g[u]=7
    volume|=sum(1<<u for i,u in t if u<16 and i in VOL)
    n=C.c_uint32(); L.rsx_fp_set_volume_mask(volume); buf=dec.buf; N=dec.N
    G=(C.c_uint8*16)(*g)
    r=L.rsx_fp_decompile_buffered_color_ex(f,len(f),C.c_uint32(c),C.c_uint32(cm),G,buf,N,C.byref(n)) if any(g) else L.rsx_fp_decompile_buffered_ex(f,len(f),C.c_uint32(c),C.c_uint32(cm),buf,N,C.byref(n))
    if r<=0: return None
    if srgb and not c&0x40: L.rsx_fp_apply_srgb_output(buf,N)
    if alpha is not None: L.rsx_fp_apply_alpha_test_buffered(buf,N,alpha)
    un=sum(1<<u for i,u in t if i==0x26 and u<16 and us>>u&1)
    if un and mask: L.rsx_fp_apply_unnorm_scale(buf,N,un,((C.c_uint32*2)*16)(*[mask]*16),cm|volume)
    if dec.wpos(f): L.rsx_fp_apply_shader_window_scaled(buf,N,win,b'fp_alpha.y' if scaled else None)
    s=buf.value; p=X.regs_text(s,len(s))
    if p: s=C.string_at(p); X.regs_free(p)
    return s.decode('latin1')
if __name__=='__main__':
    pack={s:k for k,s in ps.items()}; hit=collections.Counter(); got=set(); by={}
    todo=[x for x in rep if x in inpack]
    first=0
    for x in todo:
        V=[('as in play',{}),('mask off (4x4)',dict(mask=(4,4)))]
        V+=[(n+', 360 lines',dict(k,win=0x1168)) for n,k in V[:1]]
        V+=[('alpha test',dict(alpha=0x204)),('alpha test, mask off',dict(alpha=0x204,mask=(4,4)))]
        V+=[('no sRGB out',dict(srgb=False)),('no sRGB out, 360',dict(srgb=False,win=0x1168)),('no sRGB, no gamma',dict(srgb=False,gam=set())),('no sRGB, no gamma, 360',dict(srgb=False,gam=set(),win=0x1168))]
        V+=[(n+' [render scale 1]',dict(k,scaled=False)) for n,k in list(V)]
        for nm,kw in V:
            s=text(x,**kw)
            if s in pack and pack[s] not in got: got.add(pack[s]); hit[nm]+=1; by.setdefault(x,[]).append(nm)
    print('texts of one variant tried per program',len(V)); print('programs in the pack',len(todo),'with at least one exact text',len(by),'exact texts',len(got),'of',len(ps),dict(hit))
    import difflib
    Cn={}
    for q,t in ps.items(): Cn.setdefault(canon(t),[]).append(q)
    pat=collections.Counter(); nd=collections.Counter()
    for x in todo:
        if x in by: continue
        best=None
        for q in Cn[canS[x]]:
            for kw in ({},dict(scaled=False)):
                a=ps[q].split('\n'); b=text(x,**kw).split('\n'); d=[l for l in difflib.unified_diff(a,b,'pack','made',lineterm='',n=0) if l[:2]!='@@'][2:]
                if best is None or len(d)<len(best): best=d
        nd[min(len(best)//2,20)]+=1
        if len(best)<=8:
            for l in best:
                if l[0]=='-': pat[re.sub(r'\d+(\.\d+)?','N',l[:230])]+=1
    print(nd.most_common(10)); print('\n'.join('%d %s'%(n,p) for p,n in pat.most_common(14)))
