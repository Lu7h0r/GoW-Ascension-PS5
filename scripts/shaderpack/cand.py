# The programs worth shipping: which records of a shader name the play has met, and the set that follows
import pickle,re,collections
R,VP,FP,M=pickle.load(open('sp.pkl','rb')); S,rep,ctl,canS,VB,inpack,vinpack,pm,vm=pickle.load(open('canon.pkl','rb'))
fam=collections.defaultdict(lambda: collections.defaultdict(set))
for a,nm,name,hs,ids in R:
    m=re.match(r'^([0-9A-F]{8})_([0-9A-F]{8})$',name)
    for i in ids: fam[m[1] if m else name][m[2] if m else 'other'].add(S[i[1]])
kind=collections.Counter(); kp=collections.Counter(); prog=collections.defaultdict(set)
for n,v in fam.items():
    k='+'.join(sorted(v)) if len(v)<4 else '%d suffixes'%len(v)
    kind[k]+=1
    for s,p in v.items(): prog[(k,s)]|=p
for (k,s),p in sorted(prog.items(),key=lambda z:-len(z[1]))[:24]: print('%-40s %-9s programs %6d in pack %5d'%(k,s,len(p),len(p&inpack)))
print(kind.most_common(8))
def pick(v):
    if '00000000' in v: return v['00000000']|v.get('651291EA',set())
    return set().union(*(p for s,p in v.items() if s not in('C0EFD9EB','421150A8')))
want=set()
for n,v in fam.items(): want|=pick(v)
print('wanted',len(want),'covers',len(want&inpack),'of',len(inpack))
W=collections.defaultdict(set); A=collections.defaultdict(set); PW=collections.defaultdict(set)
for a,nm,name,hs,ids in R:
    for i in ids:
        x=S[i[1]]
        if x in want: W[(a,nm)].add(x); A[a].add(x); PW[(a,nm)].add((i[0],x))
print({a:(len(s),len(s&inpack)) for a,s in A.items()})
import statistics as st
z=sorted((len(v) for v in PW.values()),reverse=True); print('pairs a WAD: median',st.median(z),'mean %.0f'%st.mean(z),'max',z[:8])
h=[(n,len(s),len(s&inpack)) for (a,n),s in W.items() if a=='HECA.PSARC']; print(sorted(h,key=lambda t:-t[1])[:18])
pickle.dump(want,open('want.pkl','wb'))
