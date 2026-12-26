# First version of the shader extractor: reads every RSX program pair (vertex + fragment) of the game out of its PSARC archives.
# usage: extract.py OUT.pkl ARCHIVE.PSARC...
# A shader is a class-8 record (00010008, name hash, size, 00010000, 00000014) in a .WAD or .AS file:
#   +0x2c programs n; +0x34 + 4i: offset of program i from +0x1c, there: VP block size, FP block size, ...,
#   +0x78 / +0x7c: offsets of the VP and FP block, each from its own word
#   VP block: u16 instruction count, +4 input mask, +8 output mask, +0x10 u16 offset of the branch table (0: none), +0x12 u16 offset of the ucode (big-endian words)
#   FP block: ucode size, +4 coordinate masks, +8 shader control, +0x10 offset of the ucode (words as in guest memory),
#             +0x14 patched constants n, +0x18 their offsets
import sys,re,struct,hashlib,pickle,time,os
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from psarcfz import Psarc
RX=re.compile(rb'\x00\x01\x00\x08(....)(\x00...)\x00\x01\x00\x00\x00\x00\x00\x14',re.S)
MAT=re.compile(rb'\x00\x01(..)(....)(MAT_[\x21-\x7e]{1,51})\x00',re.S)
def samplers(b,B):
    """[(semantic id, texture unit)] of the fragment program: table 12 of the head, up to table 2."""
    a=[B+0x34+4*j+struct.unpack_from('>I',b,B+0x34+4*j)[0] for j in (12,2)]
    if not 0<=a[1]-a[0]<=128: return None
    return tuple((i>>4,u>>9) for i,u in struct.iter_unpack('>HH',b[a[0]:a[1]&~3 if (a[1]-a[0])%4==0 else a[0]]))
def programs(b,D):
    u=lambda o: struct.unpack_from('>I',b,o)[0]
    sz=u(D+8); n=u(D+0x2c); out=[]
    if not 0<n<=64: return None
    for i in range(n):
        B=D+0x1c+u(D+0x34+4*i)
        if B+0x80>D+sz+64: return None
        V=B+0x78+u(B+0x78); F=B+0x7c+u(B+0x7c)
        if max(V,F)>D+sz+64: return None
        ni=struct.unpack_from('>H',b,V)[0]; vo=struct.unpack_from('>H',b,V+0x12)[0]; vp=b[V+vo:V+vo+16*ni]
        fz=u(F); fo=u(F+0x10); fp=b[F+fo:F+fo+fz]
        if len(fp)!=fz or len(vp)!=16*ni or not fz: return None
        out.append((vp,u(V+4),u(V+8),fp,u(F+8),u(F+4),u(F+0x14),samplers(b,B),b[B:B+0x4c]))
    return out
if __name__=='__main__':
    R=[]; VP={}; FP={}; T0=time.time(); BAD=[]; MATS={}
    for a in sys.argv[2:]:
        p=Psarc(a); t=time.time(); nb=k=0
        for i in range(1,p.n):
            nm=p.names[i].rsplit('/',1)[-1]
            if nm.upper().rsplit('.',1)[-1] not in ('WAD','AS'): continue
            b=p.read(i); nb+=len(b)
            for m in RX.finditer(b):
                D=m.start()
                try: q=programs(b,D)
                except struct.error: q=None
                name=b[D-56:D].split(b'\0')[0].decode('latin1')
                if not q: BAD.append((a,nm,hex(D),name)); continue
                ids=[]
                for vp,im,om,fp,fc,tm,nc,sa,h in q:
                    hv=hashlib.md5(vp).digest()[:8]; hf=hashlib.md5(fp).digest()[:8]
                    VP.setdefault(hv,vp); FP.setdefault(hf,fp); ids.append((hv,hf,fc,im,om,tm,sa,h))
                R.append((a,nm,name,m[1][::-1].hex(),ids)); k+=1
            if nm.upper().endswith('.WAD'):
              for m in MAT.finditer(b):
                sz=struct.unpack('>I',m[2])[0]; D=m.start()+64
                if sz<1<<16 and b[D:D+4]==b'\0\0\0\x08': MATS.setdefault((a,nm,m[3].decode(),D),bytes(b[D:D+sz]))
            del b
        print('%-20s %5.0f MB, %6d shader records, %5d VP %5d FP so far, %.0f s'%(a,nb/1e6,k,len(VP),len(FP),time.time()-t),flush=True)
    pickle.dump((R,VP,FP,MATS),open(sys.argv[1],'wb'),protocol=4)
    print('records',len(R),'not read',len(BAD),BAD[:4],'VP',len(VP),'FP',len(FP),'material records',len(MATS),'%.0f s'%(time.time()-T0))
