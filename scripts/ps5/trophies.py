"""trophies.py <console ip> check | remove | allow : Ascension's own set in the PS5's trophy list (NPWR98200_00).
check   reads only: is the set there, how many are earned, and are all other sets byte for byte as in the backup (work/trophies/backup-*)
remove  the helper deletes the two folders of NPWR98200_00, nothing else, and the game leaves it out from then on (then restart the console); close the game first
allow   the game may add it again (deletes off.txt)"""
import sys, ftplib, io, glob, hashlib, os
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + '/../trophies'); sys.stdout.reconfigure(encoding='utf-8')
from trptitle import *
SET = 'NPWR98200_00'; ip, cmd = sys.argv[1], sys.argv[2]
f = ftplib.FTP(); f.connect(ip, 2120, 20); f.login(); f.voidcmd('TYPE I')
def get(p):
    b = io.BytesIO()
    try: f.retrbinary('RETR ' + p, b.write); return b.getvalue()
    except ftplib.error_perm: return None
def names(p):
    o = []
    try: f.retrlines('LIST ' + p, o.append)
    except ftplib.error_perm: return []
    return [x.split(None, 8)[8] for x in o if len(x.split(None, 8)) > 8 and x.split(None, 8)[8] not in ('.', '..')]
B = sorted(glob.glob(HERE + '/../../work/trophies/backup-*'))[-1]; user = os.path.basename(glob.glob(B + '/user/home/*')[0])
DATA = '/user/home/%s/trophy2/nobackup/data' % user; CONF = '/user/trophy2/nobackup/conf'; OURS = (DATA + '/' + SET, CONF + '/' + SET)
if cmd == 'check':
    b = get(OURS[0] + '/TRPTITLE.DAT'); u = get(OURS[1] + '/TROPHY.UCP')
    if b: h, s = load(b); T = tables(s); print('record: %d bytes, earned %s' % (len(b), mask(s[rec(T, 0x600):], 0x80)))
    else: print('record: none')
    print('set:', '%d bytes, %s' % (len(u), 'whole' if hashlib.sha1(u[:0x1c] + bytes(20) + u[0x30:]).digest() == u[0x1c:0x30] else 'DAMAGED') if u else 'none')
    same = changed = 0
    for p in sorted(glob.glob(B + '/user/home/*/trophy2/nobackup/data/*/*')):
        q = DATA + '/' + '/'.join(p.replace('\\', '/').split('/')[-2:]); ok = get(q) == open(p, 'rb').read(); same += ok; changed += not ok
        if not ok: print('differs from the backup:', q)
    extra = set(names(DATA)) - {os.path.basename(p) for p in glob.glob(B + '/user/home/*/trophy2/nobackup/data/*')} - {SET}
    print('other sets: %d as in the backup, %d different%s' % (same, changed, ', new since then: %s' % sorted(extra) if extra else ''))
elif cmd == 'remove':   # done by the helper itself (this FTP server may not have the rights in /user)
    import socket, time
    J = '/data/GOWA/gamedata/trophies/ps5/'
    elf = open(sorted(glob.glob(HERE + '/../../out/ps5-v*/PPSA98200/trophies/gowa-trophies.elf'))[-1], 'rb').read()
    job = int(time.time()) * 8 % 2**32
    f.storbinary('STOR ' + J + 'list.txt', io.BytesIO(('remove %s job %d\n' % (user, job)).encode()))
    with socket.create_connection((ip, 9021), 20) as s: s.sendall(elf); s.shutdown(socket.SHUT_WR)
    for _ in range(20):
        time.sleep(0.5); r = get(J + 'result.txt')
        if r and b' job %d ' % job in r: break
        r = None
    print(r.decode() if r else 'no answer from the helper')
elif cmd == 'allow':
    try: print(f.delete('/data/GOWA/gamedata/trophies/ps5/off.txt'))
    except ftplib.error_perm as e: print(e)
f.quit()
