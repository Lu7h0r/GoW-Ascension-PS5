#!/usr/bin/env python3
"""What is left of "other rubbish": the operations of the lifted code that may read what an INDIRECT call left behind in a register nobody
gives back. Direct calls hand over every register a callee reads, set or not (EXACT in ipra_solve.py), so nothing else can differ.

    python3 ipra_left.py --contracts Q.pickle

Forward over the whole program: indirect calls leave a mark in the volatile registers outside the contract, direct calls and returns pass
it on, a write takes it away. One set per function for all its callers, so it lists too many rather than too few."""
import argparse, collections, os, pickle, sys
for d in ("..", "../tools"): sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), d))
import ipra_solve as S
from ipra_ir import *
ap = argparse.ArgumentParser(); ap.add_argument("--contracts", required=True)
Q = pickle.load(open(ap.parse_args().contracts, "rb")); P = Q.P; VOL = SYNC & ~S.NV & ~(1 << LR) & ~4 & ~(1 << 13) & ~2 & ~(1 << CTR)
Tin=collections.Counter(); Tout={}; rd={}
LEFT=Q.indmod&~Q.irl&VOL
def run(f,note=False):
    IN={0:Tin[f.name]}; w=[0]; out=0; push=[]; R=[]
    while w:
        b=w.pop(); T=IN[b]; ok=True
        for i in f.blocks[b]:
            k=f.K[i]
            if k in("op","if","switch"):
                if k!="op" or not Q.isdead(f,i):
                    x=f.R[i]&T&VOL&~f.home.get(i,0)
                    if x and note: R.append((i,x))
                T&=~f.W[i]
            elif k in("call","tail"):
                g=P[f.P[i]]; t=T&(g.hin|g.hrl); push.append((g.name,t))
                if k=="tail": out|=Tout.get(g.name,0); ok=False; break
                T=T&~g.archmod|Tout.get(g.name,0)&g.archmod
            elif k=="icall": T=T&~Q.indmod|LEFT
            elif k=="hle": T&=~S.HLE_MOD
            elif k=="sys": T&=~S.SYS_MOD
            elif k in("ret","trap","tret"):
                if k=="ret": out|=T
                ok=False; break
            if i in f.stop: ok=False; break
        if ok:
            for j in f.bsucc[b]:
                n=T|IN.get(j,0)
                if j not in IN or IN[j]!=n: IN[j]=n; w.append(j)
    return out,push,R
todo=set(Q.reach); p=0
while todo:
    nxt=set(); p+=1
    for x in todo:
        f=P[x]; o,push,_=run(f)
        if o!=Tout.get(x,0): Tout[x]=o|Tout.get(x,0); nxt|={c for c in Q.callers[x] if c in Q.reach}
        for g,t in push:
            if t&~Tin[g]: Tin[g]|=t; nxt.add(g)
    todo=nxt
C=collections.Counter(); ex={}
for x in Q.reach:
    for i,m in set(run(P[x],True)[2]):
        C[x]+=1; ex.setdefault(x,[]).append((",".join(name(b) for b in bits(m)),str(P[x].P[i][1])[:80] if P[x].K[i]=="op" else str(P[x].P[i])[:80]))
print(p,"passes;",sum(C.values()),"operations in",len(C),"functions")
for x,c in C.most_common(200): print("%4d %s%s %s"%(c,x," taken" if P[x].taken else ""," | ".join("%s: %s"%e for e in sorted(set(ex[x]))[:2])))
