"""tex-load-report.py <log> ...: of a run with LD_LOAD_STATS=1 (and LD_TEX_MISS_STATS=1): the seconds in which textures came in, how many were ones the
cache already held at another address (dup / moved), how many were shared instead of decoded, and what they cost the draw thread."""
import re,sys
for f in sys.argv[1:]:
    t=open(f,errors='replace').read(); R=[]
    for m in re.finditer(r'\[load\] t=([\d.]+) fr=(\d+) .*?tex (\d+) \(new (\d+) chg (\d+)\) ([\d.]+) ms max ([\d.]+) ([\d.]+) MB ev (\d+) hash ([\d.]+) ms dup (\d+) \(moved (\d+)\) lru ([\d.]+) ms miss ([\d.]+) ms shared (\d+) \(([\d.]+) ms\)',t):
        R.append([float(x) for x in m.groups()])
    s=lambda k:sum(r[k] for r in R)
    print(f, '%d s: new %d (moved copies %d = %.0f%%), shared %d, changed %d, %.0f MB; miss time %.0f ms (sharing %.1f ms)'%(len(R),s(3),s(11),100*s(11)/max(1,s(3)),s(14),s(4),s(7),s(13),s(15)))
    for r in sorted(R,key=lambda r:-r[13])[:4]: print('   t=%.0f fr=%d new %d moved %d shared %d %.0f MB: %.0f ms in that second'%(r[0],r[1],r[3],r[11],r[14],r[7],r[13]))
    a=[tuple(map(int,m)) for m in re.findall(r'\[tex-miss\] per 5s: (\d+) misses: (\d+) new \((\d+) at .*?(\d+) re-decoded after eviction \((\d+) within 1 s, (\d+) within 10 s',t)]
    if a: print('   misses %d, of them back after an eviction %d (within 1 s %d, 10 s %d)'%tuple(sum(x[k] for x in a) for k in (0,3,4,5)))
