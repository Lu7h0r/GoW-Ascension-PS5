import statistics as st, math, collections, random
R=[l.split() for l in open(__import__("sys").argv[1] if len(__import__("sys").argv)>1 else "logs/ps5/v99/cmp2.txt")]
B=collections.OrderedDict()
for v,t,f,d in R: B.setdefault((v,t),[]).append((1000/float(f),int(d)))
P=[(v.endswith('p'),st.mean([a for a,_ in x]),st.mean([d for _,d in x])) for (v,t),x in B.items()]
def fit(P):   # ms = a + b*draws + c*new, least squares over boots
    import itertools
    X=[[1,p[2]/1000,1.0 if p[0] else 0.0] for p in P]; y=[p[1] for p in P]
    A=[[sum(r[i]*r[j] for r in X) for j in range(3)]+[sum(r[i]*q for r,q in zip(X,y))] for i in range(3)]
    for i in range(3):
        k=max(range(i,3),key=lambda r:abs(A[r][i])); A[i],A[k]=A[k],A[i]
        for r in range(3):
            if r!=i: m=A[r][i]/A[i][i]; A[r]=[a-m*b for a,b in zip(A[r],A[i])]
    return [A[i][3]/A[i][i] for i in range(3)]
c=fit(P); print("ms = %.2f + %.2f per 1000 draws %+.2f ms for v00.99"%tuple(c))
random.seed(1); o=[P for P in [P] for _ in [0]]; J=[fit(P[:i]+P[i+1:])[2] for i in range(len(P))]
n=len(J); m=st.mean(J); print("leave-one-out error +- %.2f ms, range %.2f..%.2f, boots %d"%(math.sqrt((n-1)/n*sum((j-m)**2 for j in J)),min(J),max(J),n))
