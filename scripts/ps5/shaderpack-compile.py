"""shaderpack-compile.py <req.tar> <out dir> [processes]: compiles D3DCompile request files (d3dcompile-helper.py's format) with
d3dcompiler_47 in several low-priority processes; what is there already is kept. The requests of the whole game are made in WSL
from the archives (docs/shader-pack.md)."""
import importlib.util, multiprocessing as mp, os, sys, tarfile, time
KIT = os.path.join(os.environ.get("PS4_KIT", os.path.expanduser("~/ps4-kit")), "scripts", "d3dcompile-helper.py")
def load():
    s = importlib.util.spec_from_file_location("dh", KIT); m = importlib.util.module_from_spec(s); s.loader.exec_module(m); return m
def work(a):
    tar, out, i, n = a
    import ctypes; ctypes.windll.kernel32.SetPriorityClass(ctypes.windll.kernel32.GetCurrentProcess(), 0x4000)   # below normal
    dh = load(); ok = bad = 0; t = tarfile.open(tar); k = -1
    for m in t:
        if not m.isfile(): continue
        k += 1
        if k % n != i: continue
        key = os.path.basename(m.name)[:16]; dst = os.path.join(out, "dxbc", key + ".dxbc")
        if os.path.exists(dst): ok += 1; continue
        d = t.extractfile(m).read(); magic, size, kk, check = dh.REQ_HEAD.unpack_from(d, 0); body = d[dh.REQ_HEAD.size:]
        if magic != dh.REQ or len(body) != size or "%016x" % kk != key: bad += 1; continue
        hr, code, msg, r = dh.compile_body(body); dh.keep_result(out, kk, check, hr, code, msg)
        if hr < 0x80000000 and code: ok += 1
        else: bad += 1
    return ok, bad
if __name__ == "__main__":
    tar, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]); n = int(sys.argv[3]) if len(sys.argv) > 3 else 6
    for d in ("dxbc", "fail", "src"): os.makedirs(os.path.join(out, d), exist_ok=True)
    t0 = time.time()
    with mp.Pool(n) as p: r = p.map(work, [(tar, out, i, n) for i in range(n)])
    print("compiled", sum(a for a, _ in r), "failed", sum(b for _, b in r), "in %.0f s" % (time.time() - t0))
