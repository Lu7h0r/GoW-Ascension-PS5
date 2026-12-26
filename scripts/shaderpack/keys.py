# keys.tsv: for every program worth shipping its request keys (the pack's / the console cache's file names) and the level files it is in
from makereq import *
want=pickle.load(open('want.pkl','rb')); W=collections.defaultdict(set); PR=collections.defaultdict(set)
for a,nm,name,hs,ids in R:
    for i in ids:
        x=S[i[1]]
        if x in want: W[x].add(a.split('.')[0]+'/'+nm); PR[(i[0],x)].add(nm)
FM=collections.defaultdict(set); NM=collections.defaultdict(set)
for a,nm,name,hs,ids in R:
    m=re.match(r'^([0-9A-F]{8})_([0-9A-F]{8})$',name)
    if m: FM[m[1]].add(m[2])
    for i in ids: NM[S[i[1]]].add(m[1] if m else '')
def variants(x):   # what the pack's texts show: half-height targets with sampler id 0x2d, alpha test only on names without the C0EFD9EB record
    v=[('play',{})]
    if any(i==0x2d for i,u in SA[x] or ()): v.append(('360',dict(win=0x1168)))
    if any('C0EFD9EB' not in FM[n] for n in NM[x]): v.append(('alpha',dict(alpha=0x204)))
    return v
have=set(int(os.path.basename(f)[:16],16) for f in one); n=collections.Counter(); keys=set(); size=0
with open('keys.tsv','w') as o:
    for x in sorted(want):
        seen=set(); row=[]
        for nm,kw in variants(x):
            t=text(x,**kw)
            if not t or t in seen: continue
            seen.add(t); k,b=req(t); keys.add(k); n[nm]+=1; n[nm+' in pack']+=k in have; size+=len(b); row.append('%s=%016x'%(nm,k))
        o.write('%016x\t%s\t%s\n'%(x,' '.join(row),','.join(sorted(W[x]))))
print('programs',len(want),'program pairs',len(PR),dict(n),'distinct keys',len(keys),'of them in the pack',len(keys&have),'request bytes %.0f MB'%(size/1e6))
