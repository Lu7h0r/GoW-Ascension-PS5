"""Whole-program liveness of the volatile condition flags (cr0, cr1, cr5-7, CA) in the lifted PPU code."""
import re,sys,glob,collections,pickle
from concurrent.futures import ProcessPoolExecutor
VOL=0xFF000FFF|(1<<32); CA=1<<32; ALL=0xFFFFFFFF|CA
HEAD=re.compile(r"^void ((?:func|ppn)_[0-9A-Fa-f]+)\(ppu_context\* ctx\) \{")
PPN=re.compile(r"\b(ppn_[0-9A-Fa-f]+)\(ctx\); return;")   # a function's way into its tuned copy (ppu_native.cpp): the copy reads what a tail call's target would
rd1=re.compile(r"\(cr_ >> \(31 - (\d+)\)\) & 1"); rd2=re.compile(r"\(\(?cr_ >> (\d+)\) & 1\)?"); rd3=re.compile(r"\(cr_ >> (\d+)\) & 0xF\b")
wr1=re.compile(r"cr_ = \(cr_ & ~\(0xFu << (\d+)\)\)"); wr2=re.compile(r"cr_ = \(cr_ & ~\(1u << \(31 - (\d+)\)\)\)"); wr3=re.compile(r"cr_ = \(cr_ & (~?)0x([0-9A-Fa-f]+)u\)"); wr4=re.compile(r"\bcr_ = \(uint32_t\)r\d+_;")
mf=re.compile(r"\br(\d+)_ = cr_;"); mfm=re.compile(r"\br\d+_ = cr_ & 0x([0-9A-Fa-f]+)u;")
GO=re.compile(r"goto (loc_[0-9A-Fa-f]+);"); CALL=re.compile(r"\b(func_[0-9A-Fa-f]+)\(ctx\)"); TR=re.compile(r"g_trampoline_fn = \(void\(\*\)\(void\*\)\)(func_[0-9A-Fa-f]+);")
LAB=re.compile(r"^(loc_[0-9A-Fa-f]+):")
def flags(l):
    """(reads, kills, odd text)"""
    R=W=0; t=l
    if "cr_" in l or "xer_" in l:
        for m in rd1.finditer(t): R|=1<<(31-int(m.group(1)))
        t=rd1.sub("",t)
        for m in rd3.finditer(t): R|=0xF<<int(m.group(1))
        t=rd3.sub("",t)
        for m in rd2.finditer(t): R|=1<<int(m.group(1))
        t=rd2.sub("",t)
        for m in wr1.finditer(t): W|=0xF<<int(m.group(1))
        t=wr1.sub("",t)
        for m in wr2.finditer(t): W|=1<<(31-int(m.group(1)))
        t=wr2.sub("",t)
        for m in wr3.finditer(t):
            v=int(m.group(2),16); W|=v if m.group(1) else (~v&0xFFFFFFFF)
        t=wr3.sub("",t)
        if wr4.search(t): W|=0xFFFFFFFF; t=wr4.sub("",t)
        for m in mfm.finditer(t): R|=int(m.group(1),16)
        t=mfm.sub("",t)
        if mf.search(t): R|=0x00FFF000|(1<<33); t=mf.sub("",t)     # mfcr: bit 33 marks a whole read
        t=t.replace("ctx->cr = cr_;","").replace("cr_ = ctx->cr;","").replace("ctx->xer = xer_;","").replace("xer_ = ctx->xer;","")
        if "(xer_ >> 29) & 1" in t: R|=CA; t=t.replace("(xer_ >> 29) & 1","")
        t=t.replace("(xer_ >> 31) & 1","").replace("(xer_ >> 31) << 28","")
        if "xer_ = (xer_ & ~(1u << 29))" in t: W|=CA; t=t.replace("xer_ = (xer_ & ~(1u << 29))","")
        if re.search(r"ppc_sra[wd]\(&xer_",t): W|=CA; t=t.replace("(&xer_","")
    odd=l if re.search(r"\b(cr_|xer_)\b|ctx->cr\b|ctx->xer\b",t) else None
    return R,W,odd
def one(path):
    out=[]; fn=None; body=[]
    for l in open(path,encoding="latin-1"):
        m=HEAD.match(l)
        if m: fn=m.group(1); body=[]; continue
        if fn:
            if l.startswith("}"): out.append((path,fn,body)); fn=None
            else: body.append(l.strip())
    res={}
    for path,fn,body in out:
        n=len(body); lab={}
        for i,l in enumerate(body):
            m=LAB.match(l)
            if m: lab[m.group(1)]=i
        nodes=[]; odd=[]
        for i,l in enumerate(body):
            R,W,o=flags(l)
            if o: odd.append(o)
            cond=l.startswith("if "); succ=[]
            for g in GO.findall(l):
                if g in lab: succ.append(lab[g])
                else: odd.append("no label "+l)
            tr=TR.findall(l)+PPN.findall(l); ret="return;" in l
            if not ((ret or GO.search(l)) and not cond): succ.append(i+1)
            calls=CALL.findall(l)
            ind="ps3_indirect_call(ctx)" in l; sc="lv2_syscall(ctx)" in l or "ps3_hle_call(" in l
            if l.startswith("switch"): odd.append(l); succ.append(i+1); succ=sorted(set(succ)); ind=False   # its indirect call is the default case only: the function keeps its flags in ctx
            if "(ctx)" in l and not(calls or ind or sc or tr): odd.append("call? "+l)
            nodes.append((R,W,succ,tuple(calls),ind,sc,tuple(tr),ret))
        res[fn]=(path[-7:-4],nodes,odd)
    return res
def solve(nodes,LI,acr=None):
    n=len(nodes); IN=[0]*(n+1); ch=True
    pred=[[] for _ in range(n+1)]
    for i,x in enumerate(nodes):
        for s in x[2]: pred[s].append(i)
    work=list(range(n)); inw=[True]*n
    while work:
        i=work.pop(); inw[i]=False
        R,W,succ,calls,ind,sc,tr,ret=nodes[i]; o=0
        for s in succ: o|=IN[s]
        for t in tr: o|=LI.get(t,0)
        if calls or ind or sc:
            o&=~VOL
            for c in calls: o|=LI.get(c,0)
        v=(o&~W)|R
        if v!=IN[i]:
            IN[i]=v
            for p in pred[i]:
                if not inw[p]: inw[p]=True; work.append(p)
    if acr is not None:
        for i,x in enumerate(nodes):
            if x[3] or x[4] or x[5]:
                o=0
                for s in x[2]: o|=IN[s]
                if o&VOL: acr.append((x[3] or ("indirect" if x[4] else "syscall/hle"),o&VOL,i))
    return IN[0] if n else 0
def main():
    P={}
    with ProcessPoolExecutor(12) as ex:
        for r in ex.map(one,sorted(glob.glob(sys.argv[1]+"/ppu_recomp_0*.cpp"))): P.update(r)
    print(len(P),"functions"); odd=collections.Counter()
    for fn,(f,nodes,o) in P.items():
        for x in o: odd[re.sub(r"[0-9A-Fa-f]{6,}|\d+","#",x)[:150]]+=1
    print("odd statements:",sum(odd.values())); [print("  ",n,k) for k,n in odd.most_common(25)]
    LI={}; it=0
    while True:
        ch=0
        for fn,(f,nodes,o) in P.items():
            v=solve(nodes,LI)&VOL
            if v!=LI.get(fn,0): LI[fn]=v; ch+=1
        it+=1; print("pass",it,"changed",ch,"functions with flags live at entry",sum(1 for v in LI.values() if v))
        if not ch: break
    for fn,v in sorted(LI.items()):
        if v: print("  entry-live",fn,P[fn][0],hex(v))
    ac=collections.Counter(); lst=[]
    for fn,(f,nodes,o) in P.items():
        a=[]; solve(nodes,LI,a)
        for c,b,i in a: ac[(str(c),hex(b))]+=1; lst.append((fn,f,c,hex(b),i))
    print("flags read after a call:",len(lst)); [print("  ",x) for x in lst[:60]]
    pickle.dump((LI,lst),open(sys.argv[2],"wb"))
if __name__=="__main__": main()
