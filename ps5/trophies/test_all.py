"""test_all.py (PC, in WSL): the whole way, on a copy of a profile's trophy folders: the game's side (ps5/kit/ps5_trophies.c), a stand-in for
the console's ELF loader, the helper. Usage: test_all.py <backup folder> <TROPHY.UCP> <set.json> <SET> [1|2|3]. No console, nothing outside /tmp."""
import sys, os, glob, json, subprocess, shutil, hashlib, socket, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + '/../../scripts/trophies')
from trptitle import *
BK, UCP, SJ, SET = sys.argv[1:5]; part = sys.argv[5] if len(sys.argv) > 5 else ''; R = '/tmp/trall' + part; P = 29021 + int(part or 0); U = '13a3e69d'
shutil.rmtree(R, ignore_errors=True); os.makedirs(R + '/bin'); T0 = json.load(open(SJ, encoding='utf-8')); n = len(T0)
G = dict(P=1, G=2, S=3, B=4); san = ['-g', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
subprocess.check_call(['gcc', '-std=gnu11', *san, '-DROOT="%s"' % R, '-o', R + '/bin/helper', HERE + '/helper.c', HERE + '/trophy_record.c'])
open(R + '/bin/game.c', 'w').write('''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
void ps5_trophies_state(int, const char*, const unsigned char*, const unsigned long long*);
int sceUserServiceGetInitialUser(int* u) { *u = (int)strtoul(getenv("TUSER"), 0, 16); return 0; }
int main(int c, char** v) { char g[200]; unsigned char h[200]; unsigned long long t[200]; int n = strlen(v[1]);
  /* game <grades> <hidden 0/1...> then rounds of "id:time,id:time" 3.2 s apart, all at once when a round starts with + */
  for (int i = 0; i < n; i++) { g[i] = v[1][i]; h[i] = v[2][i] == '1'; t[i] = 0; }
  for (int r = 3; r < c; r++) { char* p = v[r]; int now = *p == '+'; p += now; while (*p) { int i; unsigned long long x; int k; if (sscanf(p, "%d:%llu%n", &i, &x, &k) != 2) break; t[i] = x; p += k; if (*p == ',') p++; }
    ps5_trophies_state(n, g, h, t); if (!now) usleep(3200000); }
  usleep(1800000); fflush(stdout); return 0; }''')
subprocess.check_call(['gcc', '-std=gnu11', *san, '-D_GNU_SOURCE', '-DTR_APP="%s/app/trophies"' % R, '-DTR_ROOT="%s/data/GOWA/gamedata/trophies"' % R, '-DTR_PORT=%d' % P, '-o', R + '/bin/game', R + '/bin/game.c', HERE + '/../kit/ps5_trophies.c', '-lpthread'])
runs = []; every = []; held = []; hold = False
def clean(r): assert r.returncode in range(10) and 'Sanitizer' not in r.stderr and 'runtime error' not in r.stderr, r
def loader():
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(('127.0.0.1', P)); s.listen(4)
    while True:
        c, _ = s.accept(); b = b''
        while True:
            x = c.recv(65536)
            if not x: break
            b += x
        c.close()
        assert b == open(R + '/app/trophies/gowa-trophies.elf', 'rb').read(), 'the helper arrived damaged'
        if hold: held.append(b); continue   # a loader that takes the helper and does not run it
        r = subprocess.run([R + '/bin/helper'], capture_output=True, text=True); runs.append(r); every.append(r)
threading.Thread(target=loader, daemon=True).start()
HOME = R + '/user/home/%s/trophy2/nobackup/data' % U; CONF = R + '/user/trophy2/nobackup/conf'; JOB = R + '/data/GOWA/gamedata/trophies/ps5'
def fresh():
    for d in ('user', 'data', 'app'): shutil.rmtree(R + '/' + d, ignore_errors=True)
    shutil.copytree(BK + '/user/home/%s/trophy2' % U, R + '/user/home/%s/trophy2' % U); shutil.copytree(BK + '/user/trophy2', R + '/user/trophy2', dirs_exist_ok=True) if os.path.isdir(BK + '/user/trophy2') else None
    for p in glob.glob(HOME + '/*'):
        os.makedirs(CONF + '/' + os.path.basename(p), exist_ok=True); f = CONF + '/' + os.path.basename(p) + '/TROPHY.UCP'
        if not os.path.exists(f): open(f, 'wb').write(b'x')
    for d, _, fs in os.walk(R + '/user'):   # rights of their own, to see that ours get the same
        os.chmod(d, 0o751); [os.chmod(d + '/' + f, 0o640) for f in fs]
    os.makedirs(R + '/data/GOWA/gamedata/trophies'); os.makedirs(R + '/app/trophies'); shutil.copy(UCP, R + '/app/trophies/TROPHY.UCP'); open(R + '/app/trophies/gowa-trophies.elf', 'wb').write(os.urandom(111720)); runs.clear()
def snap(): return {p: hashlib.sha256(open(p, 'rb').read()).hexdigest() for d, _, fs in os.walk(R + '/user') for p in (d + '/' + f for f in fs) if SET not in p}
gr = ''.join(t['grade'] for t in T0); hi = ''.join('1' if t['hidden'] else '0' for t in T0)
def game(*rounds, user=U, env={}, exe='/bin/game'):
    r = subprocess.run([R + exe, gr, hi, *rounds], capture_output=True, text=True, env=dict(os.environ, TUSER=user, **env)); clean(r); assert r.returncode == 0; [clean(x) for x in every]
    return r.stdout
def earned():
    h, s = load(open(HOME + '/' + SET + '/TRPTITLE.DAT', 'rb').read()); T = tables(s); o = {}
    for i in range(n):
        b = s[rec(T, 0x800, i):]
        if u32(b, 0x14): o[i] = u64(b, 0x20) // 10**6 - 62135596800
    assert mask(s[rec(T, 0x600):], 0x80) == sorted(o) == mask(s[rec(T, 0x700):], 0x40); return o
def none(): assert not os.path.exists(HOME + '/' + SET) and not os.path.exists(CONF + '/' + SET)
A = {2: 1796068027, 3: 1796176078, 4: 1796271157, 7: 1796233829, 16: 1796288495, 20: 1796221756, 21: 1796222089, 22: 1796268969}; a = ','.join('%d:%d' % x for x in A.items())

if part in ('', '1'):
  fresh(); before = snap()
  o = game(a, a, '5:1796300000'); assert o.count('PS5 list') == 3 and 'record made, 8 newly' in o and 'up to date, 8' in o and 'record updated, 1 newly' in o, o
  assert len(runs) == 2 and earned() == {**A, 5: 1796300000} and snap() == before and open(CONF + '/' + SET + '/TROPHY.UCP', 'rb').read() == open(UCP, 'rb').read()
  print('ok  first list, the same list, one more trophy; every other file unchanged')
  r1 = open(HOME + '/' + SET + '/TRPTITLE.DAT', 'rb').read()
  for p in (HOME, CONF):
      m = {os.stat(x).st_mode & 0o7777 for x in glob.glob(p + '/NPWR*')} | {(os.stat(x).st_mode & 0o7777) | 0o111 for x in glob.glob(p + '/NPWR*/T*')}; assert m == {0o751}, m
  o = game(a + ',5:1796300000'); assert 'set is there;nothing new' in o and open(HOME + '/' + SET + '/TRPTITLE.DAT', 'rb').read() == r1; print('ok  next start: looked at, nothing written')
  allt = ','.join('%d:%d' % (i, 1796400000 + i) for i in range(1, n))
  o = game('+' + allt, '0:1796500000'); assert len(runs) == 4 and 'record updated, 27 newly' in o, o
  e = earned(); assert len(e) == n and all(e[k] == v for k, v in A.items()) and e[0] == 1796500000; print('ok  all of them and the platinum in one job; the first times stay')
  b = bytearray(r1); b[0x500] ^= 1; open(HOME + '/' + SET + '/TRPTITLE.DAT', 'wb').write(b); o = game(a); assert 'record made, 8' in o and earned() == A and open(HOME + '/' + SET + '/TRPTITLE.DAT.old', 'rb').read() == b and snap() == before; print('ok  a damaged record of ours: set aside, made again')

  open(JOB + '/list.txt', 'w').write('remove %s\n' % U); r = subprocess.run([R + '/bin/helper']); assert r.returncode == 0 and 'removed' in open(JOB + '/result.txt').read(); none(); assert snap() == before
  o = game(a); assert 'taken out again' in o; none(); os.remove(JOB + '/off.txt'); o = game(a); assert 'record made, 8' in o; open(HOME + '/' + SET + '/mine.txt', 'w').write('x'); open(JOB + '/list.txt', 'w').write('remove %s\n' % U); r = subprocess.run([R + '/bin/helper']); assert r.returncode == 8 and os.listdir(HOME + '/' + SET) == ['mine.txt'] and snap() == before; print('ok  the undo: both folders gone and they stay gone, all else untouched; a foreign file is never deleted')
  fresh(); before = snap(); real = sorted(glob.glob(HOME + '/NPWR*'))[0]; c0 = CONF + '/' + os.path.basename(real)
  for at, to in ((HOME + '/' + SET, real), (CONF + '/' + SET, c0)):
    os.symlink(to, at)
    for job in ('user', 'remove'):
      os.makedirs(JOB, exist_ok=True); shutil.copy(UCP, JOB); os.path.exists(JOB + '/off.txt') and os.remove(JOB + '/off.txt'); open(JOB + '/list.txt', 'w').write('remove %s\n' % U if job == 'remove' else 'user %s job 7\n' % U + ''.join('%d %d %d 0\n' % (t['id'], G[t['grade']], t['hidden']) for t in T0))
      r = subprocess.run([R + '/bin/helper']); assert r.returncode == (8 if job == 'remove' else 6) and snap() == before, (at, job, r)
    os.remove(at)
  os.remove(JOB + '/off.txt'); os.makedirs(HOME + '/' + SET); os.symlink(real + '/TRPTITLE.DAT', HOME + '/' + SET + '/TRPTITLE.DAT.tmp'); os.path.exists(JOB + '/result.txt') and os.remove(JOB + '/result.txt'); os.symlink(real + '/TRPTITLE.DAT', JOB + '/result.txt.tmp')
  o = game(a); assert 'record made, 8' in o and snap() == before; print('ok  links planted in the folders: never followed')
if part in ('', '2'):
  fresh(); before = snap(); o = game(a, user='11111111'); assert 'result 2' in o, (o, runs); none(); assert snap() == before and not os.path.exists(R + '/user/home/11111111'); print('ok  a profile with no PS5 trophies: nothing written')
  fresh(); game(a); o = game(a + ',5:1796300000', user='22222222'); assert 'another profile' in o and len(runs) == 1 and not os.path.exists(R + '/user/home/22222222'); print('ok  another profile: off')
  fresh(); o = ''.join(game('+' + a, env={k: '1' if k[0] == 'P' else '0'}) for k in ('PS3_TROPHY_DIR', 'PAD_SCRIPT', 'PAD_FILE', 'PS3_PAD_NO_HOST', 'PS3_SAVEDATA_ROOT', 'GOWA_PS5_TROPHIES')); assert o.count('off (') == 6 and not runs and not os.path.exists(JOB); none(); print('ok  tests and the switch: off')
  fresh(); os.remove(R + '/app/trophies/TROPHY.UCP'); o = game(a); assert 'no set in' in o and not runs and not os.path.exists(JOB); print('ok  no set in the title\'s folder: off')
if part in ('', '3'):
  fresh(); d = open(UCP, 'rb').read(); open(R + '/app/trophies/TROPHY.UCP', 'wb').write(d[:-5000]); o = game(a); assert 'result 3' in o, (o, runs); none(); print('ok  a cut set: refused')
  fresh(); [open(p, 'wb').write(b'junk') for p in glob.glob(HOME + '/*/TRPTITLE.DAT')]; o = game(a); assert 'result 4' in o, (o, runs); none(); print('ok  no usable model: nothing written')
  fresh(); subprocess.check_call(['gcc', '-std=gnu11', '-w', '-D_GNU_SOURCE', '-DTR_APP="%s/app/trophies"' % R, '-DTR_ROOT="%s/data/GOWA/gamedata/trophies"' % R, '-DTR_PORT=1', '-o', R + '/bin/game1', R + '/bin/game.c', HERE + '/../kit/ps5_trophies.c', '-lpthread'])
  o = game(a, exe='/bin/game1'); assert 'no ELF loader' in o; none(); o = game(a); assert 'record made' in o; print('ok  no loader: said, and done at the next start')
if part in ('', '4'):
  fresh(); o = game(a); k = open(R + '/app/trophies/TROPHY.UCP', 'rb').read()
  v = bytearray(k); v[-20] ^= 1; v[0x1c:0x30] = bytes(20); v[0x1c:0x30] = hashlib.sha1(v).digest(); open(R + '/app/trophies/TROPHY.UCP', 'wb').write(v)
  o = game(a); s = load(open(HOME + '/' + SET + '/TRPTITLE.DAT', 'rb').read())[1]; assert 'set written;record updated, 0 newly' in o and open(CONF + '/' + SET + '/TROPHY.UCP', 'rb').read() == v and s[rec(tables(s), 0x100):][0x10:0x24] == v[0x1c:0x30] and earned() == A, o; print('ok  a corrected set reaches the console without a new trophy')
  # an answer to an older job, there while the new one waits: not taken
  hold = True; p = subprocess.Popen([R + '/bin/game', gr, hi, a + ',5:1796300000', a + ',5:1796300000'], stdout=subprocess.PIPE, text=True, env=dict(os.environ, TUSER=U)); time.sleep(3.2); assert held
  open(JOB + '/result.txt', 'w').write('result 0 job 1 at 1\nold\n'); time.sleep(1); hold = False; out = p.communicate()[0]; assert 'result 0' not in out, out; assert 5 not in earned()
  o = game(a + ',5:1796300000'); assert '1 newly' in o and 5 in earned(), o; print('ok  an old answer is not taken for the new one; the trophy follows at the next start')
if part in ('', '5'):
  fresh(); before = snap(); good = open(UCP, 'rb').read(); bad = good[:0x60] + bytes(len(good) - 0x60)
  o = game(a); C = CONF + '/' + SET; os.chmod(C, 0o700); os.chmod(C + '/TROPHY.UCP', 0o600); os.chmod(HOME + '/' + SET, 0o700); open(C + '/TROPHY.UCP', 'wb').write(bad)
  o = game(a); assert 'set written;nothing new' in o and open(C + '/TROPHY.UCP', 'rb').read() == good and snap() == before, o; print('ok  a set damaged on the disk is written again')
  assert {os.stat(x).st_mode & 0o7777 for x in (C, HOME + '/' + SET)} == {0o751} and {os.stat(x).st_mode & 0o7777 for x in (C + '/TROPHY.UCP', HOME + '/' + SET + '/TRPTITLE.DAT')} == {0o640} and os.stat(JOB + '/result.txt').st_mode & 0o777 == 0o666; print('ok  rights that were lost are set again; the answer can be read by all')
  open(JOB + '/TROPHY.UCP', 'wb').write(bad); open(C + '/TROPHY.UCP', 'ab').write(b'x'); o = game(a); assert 'result 3' in o and not os.path.exists(JOB + '/TROPHY.UCP'), o; o = game(a); assert 'result 0' in o and open(C + '/TROPHY.UCP', 'rb').read() == good; print('ok  a set damaged on its way: refused, copied again at the next start')
  os.remove(HOME + '/' + SET + '/TRPTITLE.DAT'); os.mkdir(HOME + '/' + SET + '/TRPTITLE.DAT'); o = game(a); assert 'result 7' in o and 'cannot be read' in o and snap() == before, o; print('ok  a record that cannot be read is not replaced')
[clean(x) for x in every]
shutil.rmtree(R); print('all passed', part)
