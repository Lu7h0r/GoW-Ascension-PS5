import ctypes as C,os
O=os.path.expanduser('~/gowa-build/shaderpack-work/')
L=C.CDLL(O+'librsxdec.so')
class SH(C.Structure): _fields_=[('en',C.c_uint8),('func',C.c_uint8),('lin',C.c_uint8),('un',C.c_uint8)]
L.rsx_fp_structural_hash.restype=C.c_uint64; L.rsx_fp_structural_hash.argtypes=[C.c_char_p,C.c_uint32,C.c_uint64]
L.rsx_fp_program_size.argtypes=[C.c_char_p,C.c_uint32]; L.rsx_fp_program_size.restype=C.c_uint32
L.rsx_fp_texture_units.argtypes=[C.c_char_p,C.c_uint32]; L.rsx_fp_texture_units.restype=C.c_uint32
L.rsx_fp_uses_wpos.argtypes=[C.c_char_p,C.c_uint32]
SEED=1469598103934665603
N=256*1024; buf=C.create_string_buffer(N)
def shash(fp): return L.rsx_fp_structural_hash(fp,len(fp),SEED)
def size(fp): return L.rsx_fp_program_size(fp,len(fp))
def units(fp): return L.rsx_fp_texture_units(fp,len(fp))
def wpos(fp): return L.rsx_fp_uses_wpos(fp,len(fp))
def fp_hlsl(fp,ctrl,cube=0,gamma=None,shadow=None,volume=0):
    L.rsx_fp_set_volume_mask(volume); n=C.c_uint32()
    g=(C.c_uint8*16)(*(gamma or [0]*16)); s=(SH*16)()
    for u,v in (shadow or {}).items(): s[u]=SH(*v)
    r=L.rsx_fp_decompile_buffered_shadow_color_ex(fp,len(fp),C.c_uint32(ctrl),C.c_uint32(cube),s,g,buf,N,C.byref(n))
    return buf.value.decode('latin1') if r>0 else None
def vp_hlsl(vp,mask=None,vtex=0,base=0):
    L.rsx_vp_set_branch_base(base)
    if mask is None: r=L.rsx_vp_decompile_ex(vp,len(vp),vtex,buf,N)
    else: r=L.rsx_vp_decompile_compact_ex(vp,len(vp),vtex,mask,buf,N)
    return buf.value.decode('latin1') if r>0 else None
