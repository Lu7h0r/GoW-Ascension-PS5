"""fresh-report.py <gowa.log>: the shader counts at the end of a run and the long frames from the first scene on."""
import re, sys
s = open(sys.argv[1], 'rb').read().replace(b'\0', b'').decode('latin1')
for a in re.findall(r'\[d3dcompile\] (?:pack|shaders:)[^\n]*', s)[:2]: print(' ', a[:160])
m = re.findall(r'shaders: pack (\d+), cache (\d+), helper (\d+) [^,]*, \d+ connected\), vkd3d (\d+) \((\d+) failed', s)
if m: print('  at the end: from the pack %s, from the cache %s, helper %s, compiled on the console %s (failed %s)' % m[-1])
B = [0] * 6; worst = 0; hit = 0; n = 0
for r0, mx, h, b in re.findall(r'\[flush\] per 5s: r0=(\d+)[^\n]*?max_frame=(\d+)ms hitches=(\d+) frames<20/34/50/67/100/\+=([\d/]+)', s):
    c = [int(x) for x in b.split('/')]
    n += 1; worst = max(worst, int(mx)); hit += int(h); B = [x + y for x, y in zip(B, c)]
print('  %d windows of 5 s: worst frame %d ms, hitches %d, frames <20/34/50/67/100/more ms: %s' % (n, worst, hit, '/'.join(map(str, B))))
