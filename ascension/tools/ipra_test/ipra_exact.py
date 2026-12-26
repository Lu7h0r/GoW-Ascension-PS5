#!/usr/bin/env python3
"""EXACT of ipra_solve.py shown once more, without the solver's masks of what is valid: a register that a DIRECT call changed and does not
promise to give back must not reach anybody who certainly reads it (a statement, a direct callee's LIVE-IN, a return whose callers read it).

    python3 ipra_exact.py --contracts Q.pickle [--mutate]          exit code 1 when one does

Forward over the whole program, through calls, returns and pieces. --mutate takes the promises away that the ABI does not make (results
in r3, r4, f1, v2 only) and has to find thousands: the test of the test."""
import argparse, collections, os, pickle, sys
for d in ("..", "../tools"): sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), d))
import ipra_solve as S
from ipra_ir import *
ap = argparse.ArgumentParser(); ap.add_argument("--contracts", required=True); ap.add_argument("--mutate", action="store_true"); a = ap.parse_args()
Q = pickle.load(open(a.contracts, "rb")); P = Q.P; VOL = SYNC & ~S.NV & ~(1 << LR) & ~4 & ~(1 << 13) & ~2
if a.mutate:
    for q in P.values(): q.hrl &= ~(VOL & ~S.RETI)
bad=collections.Counter(); ex={}; cn=collections.Counter()
def hit(k,f,i,m):
    if m: bad[k]+=1; ex.setdefault(k,[]).append((f.name,i,[name(b) for b in bits(m)]))
# interprocedural: what a function may hand back of direct leftovers, what it may be entered with
Din=collections.Counter(); Dout=collections.Counter(); todo=set(Q.reach); first=True
def run(f,note):
    IN={0:Din[f.name]}; w=[0]; out=0; push=[]
    while w:
        b=w.pop(); D=IN[b]; ok=True
        for i in f.blocks[b]:
            k=f.K[i]
            if k in("op","if","switch","setlr"):
                if k!="setlr" and (k!="op" or not Q.isdead(f,i)):
                    cn["reads"]+=note
                    if note: hit("op",f,i,f.R[i]&D&VOL&~f.home.get(i,0))
                D&=~(f.W[i])
            elif k in("call","tail"):
                g=P[f.P[i]]; am=g.archmod
                if note: cn["calls"]+=1; hit("call",f,i,g.hin&D&VOL&~S.UNSET.get(g.name,0))
                push.append((g.name,D))
                if k=="tail": out|=Dout[g.name]; ok=False; break
                D=D&~am|(am&~g.hrl)|Dout[g.name]&am
            elif k in("icall","hle","sys","hook"):
                need,am,back,cm=Q.ends(f,i); D&=~am
            elif k in("ret","trap","tret"):
                if k=="ret":
                    out|=D
                    if note: cn["rets"]+=1; hit("ret",f,i,f.hrl&D&VOL)
                ok=False; break
            if i in f.stop: ok=False; break
        if ok:
            for j in f.bsucc[b]:
                n=D|IN.get(j,0)
                if j not in IN or IN[j]!=n: IN[j]=n; w.append(j)
    return out,push
while todo:
    nxt=set()
    for x in todo:
        o,push=run(P[x],0)
        if o&~Dout[x]: Dout[x]|=o; nxt|={c for c in Q.callers[x] if c in Q.reach}
        for g,t in push:
            if t&~Din[g]: Din[g]|=t; nxt.add(g)
    todo=nxt
for x in Q.reach: run(P[x],1)
print(dict(cn)); print("leftovers of direct calls that somebody certainly reads:", dict(bad) or "none")
for k, v in ex.items():
    print(k, len({x[0] for x in v}), "functions")
    for x in v[:12]: print("  ", *x)
sys.exit(bool(bad) != a.mutate)
