import re
def strip_gamma(l):
    while True:
        i=l.find('_rsx_gamma_input(')
        if i<0: return l
        j=i+16; d=0
        for k in range(j,len(l)):
            if l[k]=='(': d+=1
            elif l[k]==')':
                d-=1
                if d==0: break
        inner=re.sub(r', \d+u$','',l[j+1:k]); l=l[:i]+inner+l[k+1:]
TX=re.compile(r'(rsx_tex\d+\.Sample\w*\(rsx_samp\[\d+\], |_rsx_shadow\d+\()')
def fix_tex(l):
    """Coordinates of every fetch without the parts that follow from texture state (dimension, size, scale, depth compare)."""
    p=0
    while True:
        m=TX.search(l,p)
        if not m: return l
        u=re.search(r'\d+',m[1])[0]; d=1; k=m.end(); e=k
        while d and e<len(l):
            if l[e]=='(': d+=1
            elif l[e]==')': d-=1
            e+=1
        a=l[k:e-1]
        a=re.sub(r' \* (float2\([^)]*\)|fp_shadow_scale\[\d+\]\.xy|fp_surf_scale\[\d+\]\.xy)','',a)
        a=re.sub(r'\.xyz\b','.xy',a); a=re.sub(r'\.xyw\b','.xyzw',a)
        new='FETCH%s(%s)'%(u,a); l=l[:m.start()]+new+l[e:]; p=m.start()+6
def canon(s):
    s=re.sub(r'\b([rh])\[(\d+)\]',r'\1_\2',s).replace('_rsx_wpos','input.position'); s=re.sub(r'\brsx_tex\[(\d+)\]',r'rsx_tex\1',s)
    m=re.search(r'\bmain\(',s).start(); out=[]
    for l in s[m:].split('\n'):
        if '_v' not in l and 'if' not in l and 'for' not in l and '}' not in l: continue
        if '_i < 48' in l or ('discard' in l and 'alpha' in l): continue
        out.append(fix_tex(strip_gamma(l)).strip())
    return '\n'.join(out)
