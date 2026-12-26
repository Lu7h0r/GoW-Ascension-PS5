"""fresh-clean.py: deletes the test cache folders of fresh-console.sh (/data/GOWA/bench-fresh-*) and nothing else."""
import ftplib
f = ftplib.FTP(); f.connect(__import__('os').environ['GOWA_PS5_HOST'], 2120, 30); f.login(); n = 0
def ls(d):
    L = []; f.retrlines('LIST ' + d, L.append)
    return [(l[0] == 'd', l.split(None, 8)[8]) for l in L if l.split(None, 8)[8] not in ('.', '..')]
def rm(d):
    global n
    f.sendcmd('SITE CHMOD 777 ' + d)   # the game makes its save folders without the right to delete for others
    for isdir, name in ls(d):
        if isdir: rm(d + '/' + name)
        else: f.delete(d + '/' + name); n += 1
    f.rmd(d)
for isdir, name in ls('/data/GOWA'):
    if isdir and name.startswith('bench-fresh-'): rm('/data/GOWA/' + name); print('deleted', name, n, 'files so far')
