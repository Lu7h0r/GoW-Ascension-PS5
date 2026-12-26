"""ucp.py <file>: lists a PS5 .ucp container (big endian; magic B228C60A, 0x40-byte entries from 0x60) and checks its digest; ucp_read() returns {name: bytes}."""
import struct,sys,hashlib
def ucp_read(b):
    magic,ver,size,n,esz=struct.unpack('>IIQII',b[:24]); assert magic==0xB228C60A and esz==0x40, (hex(magic),esz)
    out={}
    for i in range(n):
        e=b[0x60+i*0x40:0xa0+i*0x40]; name=e[:0x20].split(b'\0')[0].decode(); off,sz=struct.unpack('>QQ',e[0x20:0x30]); out[name]=(off,sz,b[off:off+sz],e[0x30:])
    return (ver,size,n,b[0x18:0x60]),out
if __name__=='__main__':
    b=open(sys.argv[1],'rb').read(); h,o=ucp_read(b); print('version %d size %d (file %d) entries %d head %s'%(h[0],h[1],len(b),h[2],h[3].hex()))
    dig=b[0x1c:0x30]
    for nm,c in (('digest zeroed',b[:0x1c]+bytes(20)+b[0x30:]),('from 0x30',b[0x30:]),('from 0x60',b[0x60:]),('all but digest',b[:0x1c]+b[0x30:])): print('  sha1',nm,hashlib.sha1(c).digest()==dig)
    for k,(off,sz,d,t) in o.items(): print('  %-28s %8x %8d %s %s'%(k,off,sz,d[:12],t.hex()))
