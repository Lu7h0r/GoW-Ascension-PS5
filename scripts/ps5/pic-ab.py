"""pic-ab.py <out dir> "<A cmds>" "<B cmds>" [rounds, 6]: the picture with two settings of the lab, where the game stands still: A/B, B/A, ...
one screenshot each. What differs between A and B on every round, and not between two of A or two of B, is the setting's doing; what
moves by itself (water, torches, a breathing body) differs inside A and inside B as well. Prints the worst 16x16 blocks and writes
<out dir>/diff.png (brighter = more), A.png and B.png (the medians). Example: pic-ab.py logs/x "sw merge 0" "sw merge 1"
"""
import glob, os, subprocess, sys
import numpy as np
from PIL import Image
P = os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")); os.chdir(P)
out, C, n = sys.argv[1], sys.argv[2:4], int(sys.argv[4]) if len(sys.argv) > 4 else 6
os.makedirs(out, exist_ok=True)
def lab(*a): return subprocess.run([sys.executable, "scripts/gowa-lab.py", os.environ["GOWA_PS5_HOST"], *a], capture_output=True, text=True, timeout=30).stdout
def shot(i):
    for c in C[i].split(";"): lab(*c.split())
    had = set(glob.glob("logs/shots/*_game.png")); lab("shot"); new = sorted(set(glob.glob("logs/shots/*_game.png")) - had)
    if not new: return None
    a = np.asarray(Image.open(new[-1]).convert("RGB"), np.float32)
    for f in new: 
        for g in (f, f.replace("_game", "_screen")):
            if os.path.exists(g): os.remove(g)   # its own shots only
    return a
S = [[], []]
for k in range(n):
    for i in ((0, 1) if k % 2 == 0 else (1, 0)):
        a = shot(i)
        if a is not None: S[i].append(a)
print("shots: A %d, B %d" % (len(S[0]), len(S[1])))
A, B = (np.stack(s) for s in S); ma, mb = np.median(A, 0), np.median(B, 0)
own = np.maximum(np.abs(A - ma).max(0), np.abs(B - mb).max(0)).max(2)       # what each does by itself
d = np.abs(ma - mb).max(2); only = np.clip(d - own, 0, None)                # what is left for the setting
h, w = (x // 16 * 16 for x in d.shape); blk = lambda x: x[:h, :w].reshape(h // 16, 16, w // 16, 16).mean((1, 3))
bo, bd, bw = blk(only), blk(d), blk(own); o = np.argsort(-bo.ravel())[:5]
print("picture %dx%d: medians differ by %.3f of 255 on average (by itself %.3f); beyond that %.4f, pixels with more than 8: %d" % (d.shape[1], d.shape[0], d.mean(), own.mean(), only.mean(), int((only > 8).sum())))
print("worst blocks: " + ", ".join("x %d y %d: %.2f (own %.2f)" % (i % bo.shape[1] * 16, i // bo.shape[1] * 16, bo.ravel()[i], bw.ravel()[i]) for i in o))
for nme, x in (("A", ma), ("B", mb), ("diff", np.repeat(np.clip(only * 8, 0, 255)[..., None], 3, 2))): Image.fromarray(x.astype(np.uint8)).save(os.path.join(out, nme + ".png"))
