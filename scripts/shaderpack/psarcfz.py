# PSARC table reader: list, or extract named entries only
import struct, sys, zlib, os
D=__import__("os").environ.get("GOWA_USRDIR","game/PS3_GAME/USRDIR/")
class Psarc:
    def __init__(s,path):
        s.f=open(path if '/' in path else D+path,'rb')
        h=s.f.read(32); assert h[:4]==b'PSAR',h[:8]
        s.ver,s.comp,s.tocl,s.esz,s.n,s.bs,s.fl=struct.unpack('>I4sIIIII',h[4:32])
        toc=s.f.read(s.tocl-32); s.e=[]
        for i in range(s.n):
            b=toc[i*s.esz:(i+1)*s.esz]
            s.e.append((b[:16],struct.unpack('>I',b[16:20])[0],int.from_bytes(b[20:25],'big'),int.from_bytes(b[25:30],'big')))
        z=toc[s.n*s.esz:]; w=2 if s.bs<=65536 else 3 if s.bs<=1<<24 else 4
        s.z=[int.from_bytes(z[i:i+w],'big') for i in range(0,len(z)-w+1,w)]
        s.names=['<manifest>']+s.read(0).decode('latin1').split('\n')
    def read(s,i,limit=None):
        _,zi,size,off=s.e[i]; out=bytearray(); s.f.seek(off)
        want=size if limit is None else min(limit,size)
        while len(out)<want:
            c=s.z[zi]; zi+=1; left=min(s.bs,size-len(out))
            if c==0: out+=s.f.read(s.bs if left==s.bs else left)
            else:
                b=s.f.read(c)
                if c==left and b[:2] not in (b'\x78\xda',b'\x78\x9c',b'\x78\x01'): out+=b
                elif s.comp==b'zlib' and b[:1]==b'\x78':
                    try: out+=zlib.decompress(b)
                    except zlib.error: out+=b
                elif s.comp==b'lzma':
                    import lzma; out+=lzma.decompress(b,format=lzma.FORMAT_ALONE)
                else: out+=b
        return bytes(out[:want])
if __name__=='__main__':
    if sys.argv[1]=='l':
        for a in sys.argv[2:]:
            p=Psarc(a); print('== %s ver %x comp %s files %d block %d flags %x'%(a,p.ver,p.comp,p.n,p.bs,p.fl))
            for i in range(1,p.n): print('%4d %12d %s'%(i,p.e[i][2],p.names[i]))
    elif sys.argv[1]=='x':
        p=Psarc(sys.argv[2])
        for i in range(1,p.n):
            if any(q.lower() in p.names[i].lower() for q in sys.argv[4:]):
                o=os.path.join(sys.argv[3],p.names[i].strip('/').replace('/','_')); open(o,'wb').write(p.read(i)); print(o,p.e[i][2])
