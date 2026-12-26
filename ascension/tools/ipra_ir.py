"""Statements of the lifted PPU code (src/recomp-wb) as a small IR: what each one reads, writes and does. Used by ipra_patch.py."""
import re
from functools import lru_cache
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from flags_liveness import flags

# ---- the variables: one bit each
GPR, FPR, VR, CR, CTR, LR, SK, HK, CS = 0, 32, 64, 96, 130, 131, 132, 133, 134   # cr0-cr7's 32 bits at 96, CA 128, mfcr 129
BC, RZ, NVAR = 152, 153, 154
REG = {"r": GPR, "f": FPR, "v": VR}
HOME = {"r": "gpr", "f": "fpr", "v": "vr"}
def name(i):
    if i < 32: return "r%d_" % i
    if i < 64: return "f%d_" % (i - 32)
    if i < 96: return "v%d_" % (i - 64)
    if i < 130: return "crbit%d" % (i - 96)
    if i >= CS: return "_cs_%d" % (i - CS + 14)
    return {CTR: "ctr_", LR: "lr", SK: "_sk", HK: "_hk"}[i]
def home(i):
    if i < 32: return "ctx->gpr[%d]" % i
    if i < 64: return "ctx->fpr[%d]" % (i - 32)
    if i < 96: return "ctx->vr[%d]" % (i - 64)
    return {CTR: "ctx->ctr", LR: "ctx->lr"}[i]
def bits(m):
    while m:
        b = m & -m
        yield b.bit_length() - 1
        m ^= b
VAR = r"(?:[rfv]\d+_|_cs_\d+|ctr_|_sk|_hk)"
def idx(t):
    if t[0] == "_": return SK if t == "_sk" else HK if t == "_hk" else CS + int(t[4:]) - 14
    if t == "ctr_": return CTR
    return REG[t[0]] + int(t[1:-1])
TOK = re.compile(r"(?<![\w])" + VAR + r"(?!\w)")
SREGS = (1 << 96) - 1                      # the registers with a home in ctx and a local: gpr, fpr, vr
SYNC = SREGS | 1 << CTR
TOC = 0x0081EF60

class Odd(Exception): pass

# ---- splitting a line into statements
COMMENT = re.compile(r"/\*.*?\*/")
def split(s):
    if "{" not in s and s.count(";") == 1 and s.endswith(";"): return [s]
    out = []; i = st = d = 0; n = len(s)
    while i < n:
        c = s[i]
        if c == "(" or c == "{" or c == "[": d += 1
        elif c == ")" or c == "}" or c == "]":
            d -= 1
            if d == 0 and c == "}":
                j = i + 1
                while j < n and s[j] == " ": j += 1
                if s.startswith("else", j): i = j + 4; continue
                out.append(s[st:i + 1].strip()); st = i + 1
        elif c == ";" and d == 0:
            out.append(s[st:i + 1].strip()); st = i + 1
        i += 1
    if s[st:].strip(): raise Odd("tail of a line: " + s)
    return [x for x in out if x and x != ";"]
def paren(s, i):
    """index after the parenthesis or brace that opens at s[i]"""
    d = 0
    for j in range(i, len(s)):
        c = s[j]
        if c in "([{": d += 1
        elif c in ")]}":
            d -= 1
            if d == 0: return j + 1
    raise Odd("unbalanced: " + s)

# ---- what a statement reads and writes
PTR = re.compile(r"^(?:const )?uint\d+_t ?\* ?(\w+) ?= ?\((?:const )?uint\d+_t ?\*\) ?&(v\d+_)$")
ASG = re.compile(r"^(?:(?:uint64_t|int64_t|uint32_t|double) )?(" + VAR + r") (=|\+=|-=|\|=|&=) ")
DSTFN = re.compile(r"\b((?:ppu_nv_(?!stvx)|vmx_v|ppn_|vm_raw_ld16)\w*|memcpy|ppu_vstu4)\((\(?&(" + VAR + r")\)?)(?=[,)])")
PURE = re.compile(r"^(?:ppc_\w+|ppu_f\w+|vmx_v\w+|ppu_nv_(?!stvx)\w+|ppn_(?:vperm|lvlx|lvrx)|__builtin_\w+|sqrt|fabs|memcpy|vm_read(?:8|16|32|64)|vm_raw_ld16|vm_stk_run_ok|ppu_vstu4|ppu_vldu4|ppu_vldf4|ppu_vstf4|if|for|sizeof|trunc|nearbyint|fma|fmaf|sqrtf)$")
FN = re.compile(r"\b([A-Za-z_]\w*)\(")
ALLOWCTX = re.compile(r"ctx->(?:vscr|fpscr|reserve_addr|reserve_value|cr|xer)\b|ppu_mtfsf\(ctx,")
CONSUME = re.compile(r"^\{ const uint32_t _rem = ppu_vram_plan_consume\(\); vm_write32\((r\d+_ \+ -?0x[0-9A-F]+), _rem\); if \(_rem\) goto (loc_[0-9A-F]+); \}$")

# ---- a second look at what is written, by other rules: a write rw() does not know would let its statement go as dead code
ASSIGN = re.compile(r"(?<![\w>.])(" + VAR + r")\s*(?:=(?!=)|\+=|-=|\*=|\|=|&=|\^=|<<=|>>=|\+\+|--)|(?:\+\+|--)\s*(" + VAR + r")(?!\w)")
ADDR = re.compile(r"&\(?(" + VAR + r")(?!\w)")
DIRECT = re.compile(r"\(\((?:const )?\w+ ?\*\) ?&(v\d+_)\)\[[^\]]*\] ?(?:=(?!=)|[-+|&^]=)")
CAST = re.compile(r"\(((?:const )?)\w+ ?\*\) ?$")
def writes(t):
    """every variable the text may write: assigned, first argument of a call, target of a non-const pointer that something is stored through"""
    w = 0
    for m in ASSIGN.finditer(t): w |= 1 << idx(m[1] or m[2])
    for m in DIRECT.finditer(t): w |= 1 << idx(m[1])
    for m in ADDR.finditer(t):
        left = t[:m.start()]; c = CAST.search(left)
        if c:
            if c[1]: continue
            left = left[:c.start()]
        a = re.search(r"(\w+) ?= ?$", left)
        if a:                                         # T* a = (T*)&v
            n = re.escape(a[1]); rest = t[m.end():]
            if re.search(r"(?<!\w)%s\[[^\]]*\](?:\[[^\]]*\])? ?(?:=(?!=)|[-+|&^]=)|\*%s ?=(?!=)|\w\(%s(?: \+ [^,)]*)?[,)]" % (n, n, n), rest): w |= 1 << idx(m[1])
        elif re.search(r"\w\($", left): w |= 1 << idx(m[1])      # f(&v, ...
        elif not re.search(r"(?:, ?|\()$", left): raise Odd("address: " + t)
    return w

def rw(text):
    """(reads, must-writes, may-writes, removable) of one operation, in the variables' bits"""
    R = W = MW = 0
    inner = text
    while inner.startswith("{") and paren(inner, 0) == len(inner): inner = inner[1:-1].strip()
    # nested conditionals: their writes are may-writes
    pieces = []; d = 0; st = 0
    def cut(s, cond):
        i = st = 0; d = 0; n = len(s)
        while i < n:
            c = s[i]
            if c in "([": d += 1
            elif c in ")]": d -= 1
            elif c == "{" and d == 0:
                if s[st:i].strip(): pieces.append((s[st:i].strip(), cond))
                j = paren(s, i); cut(s[i + 1:j - 1], cond or bool(s[st:i].strip()) or s[:i].rstrip().endswith("else")); i = j; st = i; continue
            elif c == ";" and d == 0:
                pieces.append((s[st:i].strip(), cond)); st = i + 1
            i += 1
        if s[st:].strip(): pieces.append((s[st:].strip(), cond))
    cut(inner, False)
    alias = {}
    for p, cond in pieces:
        if not p: continue
        if p.startswith("else"): p = p[4:].strip(); cond = True
        while True:                                  # `if (c) x = y;` and `for (...) stmt` without braces
            m = re.match(r"(if|for) ?\(", p)
            if not m: break
            j = paren(p, m.end() - 1); head = p[m.end():j - 1]
            for t in TOK.findall(head):
                if not W >> idx(t) & 1: R |= 1 << idx(t)
            p = p[j:].strip()
            if m.group(1) == "if": cond = True
        m = PTR.match(p)
        if m: alias[m.group(1)] = idx(m.group(2)); continue
        w = 0; q = p
        for m in DIRECT.finditer(q): MW |= 1 << idx(m[1])
        q = DIRECT.sub("", q)
        m = ASG.match(q)
        if m:
            w |= 1 << idx(m.group(1))
            q = (m.group(1) + " " if m.group(2) != "=" else "") + q[m.end():]
        m2 = DSTFN.search(q)
        while m2:
            w |= 1 << idx(m2.group(3)); q = q[:m2.start(2)] + "0" + q[m2.end(2):]
            m2 = DSTFN.search(q)
        for t in TOK.findall(q):
            if not W >> idx(t) & 1: R |= 1 << idx(t)
        for a, v in alias.items():
            if re.search(r"\b%s\b" % a, p):
                full = re.search(r"\bmemcpy\(%s, ?\w+(?: \+ \d+)?, ?16\)" % a, p)
                part = re.compile(r"\b%s\[[^\]]*\](?:\[[^\]]*\])? ?=(?!=)" % a)
                if full: w |= 1 << v; rest = p[:full.start()] + p[full.end():]
                elif part.search(p): MW |= 1 << v; rest = part.sub("", p)
                else: rest = p
                if re.search(r"\b%s\b" % a, rest) and not W >> v & 1: R |= 1 << v
        if "&xer_" in p: pass
        if cond: MW |= w
        else: W |= w; MW |= w
    fr, fw, odd = flags(text)
    if odd and "ctx->cr" not in text and "ctx->xer" not in text: raise Odd("flags: " + text)
    if fr >> 33 & 1: fr = fr & ~(1 << 33) | 0xFFFFFFFF          # mfcr reads every field
    if "ctx->cr = cr_" in text or "ctx->cr = (cr_" in text: fr |= 0xFFFFFFFF
    if "cr_ = ctx->cr" in text: fw |= 0xFFFFFFFF
    if "ctx->xer = xer_" in text: fr |= 1 << 32
    if "xer_ = ctx->xer" in text: fw |= 1 << 32
    R |= fr << CR; MW |= fw << CR
    if not any(c for _, c in pieces): W |= fw << CR
    pure = "ctx->" not in text and all(PURE.match(f) for f in FN.findall(text))
    if writes(text) & ~(MW | ("--ctr_" in text) << CTR): raise Odd("a write nobody listed: " + text)
    left = ALLOWCTX.sub("", text)
    if "ctx" in left: raise Odd("ctx: " + text)
    return R, W, MW, pure
# d[0] = d[1] = ... writes through a pointer count as may-writes above; these shapes write all of it
FULLD = [re.compile(x) for x in (
    r"i ?< ?8;.*\bp\[i\*2\] ?=.*\bp\[i\*2\+1\] ?=", r"\bd\[0\] ?= ?~\(a\[0\].*; ?d\[1\] ?= ?~\(a\[1\]",
    r"\bd\[0\] ?= ?d\[1\] ?= ?d\[2\] ?= ?d\[3\] ?= ?val;", r"\bd\[0\] ?= ?a\[0\].*; ?d\[1\] ?= ?a\[1\]", r"\bd\[0\] ?= ?\(a\[0\].*; ?d\[1\] ?= ?\(a\[1\]",
    r"for\(int i=0;i<2;i\+\+\) d\[i\]=", r"for ?\(int i ?= ?0; ?i ?< ?16; ?i\+\+\) d\[i\] ?=", r"for ?\(int i ?= ?0; ?i ?< ?4; ?i\+\+\) d\[i\] ?=", r"for ?\(int i ?= ?0; ?i ?< ?8; ?i\+\+\) d\[i\] ?=",
    r"for ?\(int i ?= ?0; ?i ?< ?16; ?i\+\+\) \(\(uint8_t\*\)&v\d+_\)\[i\] ?=")]

# ---- symbolic effects: copies, constant adds, constants, 64-bit stores and loads at a register + constant
C = r"(-?(?:0x[0-9A-Fa-f]+|\d+))(?:ULL|LL|u)?"
SYM = [(k, re.compile(r)) for k, r in (
    ("copy", r"^(" + VAR + r") = (" + VAR + r") \| 0x0;$"), ("copy2", r"^(" + VAR + r") = (" + VAR + r") \| (" + VAR + r");$"),
    ("copy", r"^(" + VAR + r") = (" + VAR + r");$"),
    ("ld4", r"^(r\d+_) = vm_read32\((r\d+_) \+ (-?0x[0-9A-F]+)\);$"),
    ("add", r"^\{ uint64_t result = (r\d+_) \+ (r\d+_); xer_ = [^;]*; (r\d+_) = result; \}$"), ("add2", r"^(r\d+_) = (r\d+_) \+ (r\d+_);$"),
    ("mask", r"^(r\d+_) = ppc_rldicl\((r\d+_), 0, 32\);$"),
    ("copyv", r"^ppu_nv_or\(&(v\d+_), &(v\d+_), &(v\d+_)\);$"),
    ("addi", r"^(r\d+_) = (r\d+_) \+ \(int64_t\)\(" + C + r"\);$"),
    ("addi", r"^\{ uint64_t _a = (r\d+_); uint64_t _r = _a \+ \(uint64_t\)\(int64_t\)\(" + C + r"\); (r\d+_) = _r; xer_ = [^;]*; \}$"),
    ("inc", r"^(r\d+_) \+= " + C + r";$"),
    ("const", r"^(r\d+_) = \(int64_t\)\(int32_t\)\(" + C + r"\);$"), ("const", r"^(r\d+_) = " + C + r";$"),
    ("lis", r"^(r\d+_) = \(int64_t\)\(int32_t\)\(\(uint32_t\)" + C + r" << 16\);$"),
    ("st", r"^vm_(?:stk_)?write64\((r\d+_) \+ " + C + r", (r\d+_)\);$"), ("st", r"^vm_stk_write64g\(_sk, (r\d+_) \+ " + C + r", (r\d+_)\);$"),
    ("st", r"^\{ uint64_t tmp; memcpy\(&tmp, &(?P<v>f\d+_), 8\); vm_(?:stk_)?write64g?\((?:_sk, )?(?P<b>r\d+_) \+ (?P<c>-?0x[0-9A-F]+), tmp\); \}$"),
    ("stv", r"^ppu_nv_stvx\(+(r\d+_) \+ (r\d+_)\)+, &(v\d+_)\);$"), ("stv1", r"^ppu_nv_stvx\(+(r\d+_)\)+, &(v\d+_)\);$"),
    ("stv", r"^\{ uint64_t ea = \(+(r\d+_) \+ (r\d+_)\)+ & ~0xFULL; vm_raw_st16\(ea, &(v\d+_)\); \}$"), ("stv1", r"^\{ uint64_t ea = \(+(r\d+_)\)+ & ~0xFULL; vm_raw_st16\(ea, &(v\d+_)\); \}$"),
    ("ld", r"^(" + VAR + r") = vm_read64\((r\d+_) \+ " + C + r"\);$"),
    ("ld", r"^\{ uint64_t tmp = vm_read64\((?P<b>r\d+_) \+ (?P<c>-?0x[0-9A-F]+)\); memcpy\(&(?P<v>f\d+_), &tmp, 8\); \}$"),
    ("ldv", r"^ppu_nv_lvx\(&(v\d+_), \(+(r\d+_) \+ (r\d+_)\)+\);$"), ("ldv1", r"^ppu_nv_lvx\(&(v\d+_), \(+(r\d+_)\)+\);$"),
    ("ldv", r"^\{ uint64_t ea = \(+(?P<a>r\d+_) \+ (?P<b>r\d+_)\)+ & ~0xFULL; vm_raw_ld16\(&(?P<v>v\d+_), ea\); \}$"), ("ldv1", r"^\{ uint64_t ea = \(+(?P<a>r\d+_)\)+ & ~0xFULL; vm_raw_ld16\(&(?P<v>v\d+_), ea\); \}$"),
    ("stux", r"^\{ uint64_t ea = (r\d+_) \+ (r\d+_); vm_write64\(ea, (r\d+_)\); (r\d+_) = ea; \}$"),
)]
def sym(t):
    """a small tuple for the symbolic walk, or None"""
    for k, r in SYM:
        m = r.match(t)
        if not m: continue
        g = m.groupdict(); a = m.groups()
        if k == "copy": return ("copy", idx(a[0]), idx(a[1]))
        if k == "copy2": return ("copy", idx(a[0]), idx(a[1])) if a[1] == a[2] else None
        if k == "ld4": return ("ld4", idx(a[0]), idx(a[1]), int(a[2], 0), 4)
        if k == "add": return ("add", idx(a[2]), idx(a[0]), idx(a[1]))
        if k == "add2": return ("add", idx(a[0]), idx(a[1]), idx(a[2]))
        if k == "mask": return ("mask", idx(a[0]), idx(a[1]))
        if k == "copyv": return ("copy", idx(a[0]), idx(a[1])) if a[1] == a[2] else None
        if k == "addi":
            if a[1][0] == "r": return ("addi", idx(a[0]), idx(a[1]), int(a[2], 0))
            return ("addi", idx(a[2]), idx(a[0]), int(a[1], 0))
        if k == "inc": return ("addi", idx(a[0]), idx(a[0]), int(a[1], 0))
        if k == "const": return ("const", idx(a[0]), int(a[1], 0))
        if k == "lis":
            v = int(a[1], 0) << 16 & 0xFFFFFFFF
            return ("const", idx(a[0]), v - (1 << 32) if v >> 31 else v)
        if k == "st":
            if g.get("v"): return ("st", idx(g["b"]), int(g["c"], 0), idx(g["v"]), 8)
            return ("st", idx(a[0]), int(a[1], 0), idx(a[2]), 8)
        if k == "stv": return ("stx", idx(a[0]), idx(a[1]), idx(a[2]), 16)
        if k == "stv1": return ("st", idx(a[0]), 0, idx(a[1]), 16)
        if k == "ld":
            if g.get("v"): return ("ld", idx(g["v"]), idx(g["b"]), int(g["c"], 0), 8)
            return ("ld", idx(a[0]), idx(a[1]), int(a[2], 0), 8)
        if k == "ldv":
            if g.get("v"): return ("ldx", idx(g["v"]), idx(g["a"]), idx(g["b"]), 16)
            return ("ldx", idx(a[0]), idx(a[1]), idx(a[2]), 16)
        if k == "ldv1":
            if g.get("v"): return ("ld", idx(g["v"]), idx(g["a"]), 0, 16)
            return ("ld", idx(a[0]), idx(a[1]), 0, 16)
        if k == "stux": return ("stux", idx(a[0]), idx(a[1]), idx(a[2]), idx(a[3]))
    return None
# any other access at a register + constant: (is a store, base, constant, bytes)
ACC = re.compile(r"\bvm_(?:stk_)?(read|write)(8|16|32|64)(?:_ref)?g?\((?:_sk, )?(r\d+_)(?: \+ (-?(?:0x[0-9A-Fa-f]+|\d+)))?(?=[,)])")
ACCX = re.compile(r"\bvm_(?:stk_)?(read|write)(8|16|32|64)g?\((?:_sk, )?\(+(r\d+_) \+ (r\d+_)\)")
def acc(t): return tuple((m[1] == "write", idx(m[3]), int(m[4], 0) if m[4] else 0, int(m[2]) // 8) for m in ACC.finditer(t))

# ---- a statement
RELOAD = re.compile(r"^(?:uint64_t |double |ppu_v128 )?([rfv])(\d+)_ = ctx->(gpr|fpr|vr)\[(\d+)\];$")
FLUSH = re.compile(r"^ctx->(gpr|fpr|vr)\[(\d+)\] = ([rfv])(\d+)_;$")
VRELOAD = re.compile(r"^memcpy\(&v_(\d+), &ctx->vr\[(\d+)\], 16\);$"); VFLUSH = re.compile(r"^memcpy\(&ctx->vr\[(\d+)\], &v_(\d+), 16\);$")
CALL = re.compile(r"^(func_[0-9A-F]{8}|ppn_[0-9A-F]{8})\(ctx\);$"); TAIL = re.compile(r"^PPU_TAIL\((func_[0-9A-F]{8})\);$")
GOTO = re.compile(r"^goto (loc_[0-9A-F]+);$"); LAB = re.compile(r"^(loc_[0-9A-Fa-f]+):$")
HLE = re.compile(r"^ps3_hle_call\((0x[0-9A-Fa-f]+)u?, ctx\);$"); HOOK = re.compile(r"^(ppu_(?:game_log|texstream_budget|vram_desc_check))\(ctx\);$")
HOOKIF = re.compile(r"^(ppu_(?:vram_guard|vram_trap|vram_shrink_check|zprepass_skip))\(ctx(?:, \d+)?\)$")
DECL = re.compile(r"^(?:int _sk;|ppu_v128 v\d+_;|ppu_vr v_\d+(?:, v_\d+)*;|uint32_t vscr_;)$")
SETLR = re.compile(r"^ctx->lr = (0x[0-9A-Fa-f]+);$"); RDLR = re.compile(r"^(r\d+_) = ctx->lr;$"); WRLR = re.compile(r"^ctx->lr = (r\d+_);$")
GATE = re.compile(r"^__atomic_load_n\(&g_ppn_on\[\d+\], __ATOMIC_RELAXED\)$")
CASE = re.compile(r"(?:case (0x[0-9A-Fa-f]+)u|default): ?")
INNERDECL = re.compile(r"^\{ ?(?:_hk =|(?:const )?(?:u?int\d+_t|double|float|int|ppu_vr)\b)")

XORSELF = re.compile(r"^ppu_nv_xor\(&(v\d+_), &(v\d+_), &(v\d+_)\);$"); GSELF = re.compile(r"^(r\d+_) = (r\d+_) [-^] (r\d+_);$")
XORSELFQ = re.compile(r"^\{ uint64_t\* d ?= ?\(uint64_t\*\)&(v\d+_); uint64_t\* a ?= ?\(uint64_t\*\)&(v\d+_); uint64_t\* b ?= ?\(uint64_t\*\)&(v\d+_); d\[0\] ?= ?a\[0\] ?\^ ?b\[0\]; d\[1\] ?= ?a\[1\] ?\^ ?b\[1\]; \}$")

@lru_cache(None)
def stm(s):
    """One statement: a tuple (kind, ...). Kinds: op, reload, flush, call, icall, icallto, sys, hle, hook, tail, ret, goto, if, switch, setlr, decl, block."""
    if s == "return;": return ("ret",)
    if DECL.match(s): return ("decl", s)
    m = RELOAD.match(s)
    if m:
        if m[2] != m[4]: raise Odd(s)
        return ("reload", REG[m[1]] + int(m[2]))
    m = FLUSH.match(s)
    if m:
        if m[2] != m[4]: raise Odd(s)
        return ("flush", REG[m[3]] + int(m[2]))
    m = VRELOAD.match(s) or VFLUSH.match(s)
    if m:
        if m[1] != m[2]: raise Odd(s)
        return ("reload" if s.startswith("memcpy(&v_") else "flush", VR + int(m[1]))
    if s in ("ctr_ = ctx->ctr;", "uint64_t ctr_ = ctx->ctr;"): return ("reload", CTR)
    if s == "ctx->ctr = ctr_;": return ("flush", CTR)
    if s in ("vscr_ = ctx->vscr;", "ctx->vscr = vscr_;"): return ("block", ())
    m = CALL.match(s)
    if m: return ("call", m[1])
    m = TAIL.match(s)
    if m: return ("tail", m[1])
    m = GOTO.match(s)
    if m: return ("goto", m[1])
    if s == "ps3_indirect_call(ctx);": return ("icall",)
    if s == "lv2_syscall(ctx);": return ("sys",)
    m = HLE.match(s)
    if m: return ("hle", m[1])
    m = HOOK.match(s)
    if m: return ("hook", m[1], s)
    m = SETLR.match(s)
    if m: return ("setlr", m[1])
    m = RDLR.match(s)
    if m: return ("op", s, 1 << LR, 1 << idx(m[1]), 1 << idx(m[1]), True, ("copy", idx(m[1]), LR), ())
    m = WRLR.match(s)
    if m: return ("op", s, 1 << idx(m[1]), 1 << LR, 1 << LR, True, ("copy", LR, idx(m[1])), ())
    m = re.match(r"^if \(", s)
    if m:
        j = paren(s, 3); c = s[4:j - 1]; rest = s[j:].strip(); els = None
        if rest.startswith("{"):
            k = paren(rest, 0); th = rest[1:k - 1]; e = rest[k:].strip()
            if e:
                if not e.startswith("else"): raise Odd(s)
                e = e[4:].strip(); els = e[1:-1] if e.startswith("{") else e
        else: th = rest
        th = seq(th); els = seq(els) if els else ()
        if c == "1": return ("block", th)
        while c.startswith("(") and paren(c, 0) == len(c): c = c[1:-1]
        if GATE.match(c): return ("gate", c, th)
        m = HOOKIF.match(c)
        if m: return ("block", (("hook", m[1], "_hk = %s;" % c), ("if", "_hk", 1 << HK, 0, th, els)))
        R, W, MW, pure = rw(c + ";")
        if "ctx" in c: raise Odd(s)
        if "--ctr_" in c: R |= 1 << CTR; W |= 1 << CTR
        return ("if", c, R, W, th, els)
    if s.startswith("switch ((uint32_t)ctx->ctr) {"):
        b = s[s.index("{") + 1:-1].strip(); ms = list(CASE.finditer(b)); cs = []
        for i, m in enumerate(ms): cs.append((m[1], seq(b[m.end():ms[i + 1].start() if i + 1 < len(ms) else len(b)].strip())))
        return ("switch", tuple(cs))
    m = CONSUME.match(s)
    if m: return ("block", seq("{ _hk = (int)ppu_vram_plan_consume(); vm_write32(%s, (uint32_t)_hk); } if (_hk) { goto %s; }" % (m[1], m[2])))
    if s.startswith("{") and not INNERDECL.match(s): return ("block", seq(s[1:-1].strip()))
    if s.startswith("{") and ("func_" in s or "PPU_TAIL" in s or "goto" in s or "indirect" in s): raise Odd(s)
    m = re.match(r"^ctx->gpr\[(\d+)\] = (.*;)$", s)
    if m: return ("block", (stm("r%s_ = %s" % (m[1], m[2])), ("flush", int(m[1]))))
    s = re.sub(r"\bv_(\d+)\b", r"v\1_", s).replace("&vscr_", "&ctx->vscr"); s = re.sub(r"\bvscr_\b", "0u", s)
    s = re.sub(r"&ctx->vr\[(\d+)\]", r"&v\1_", s) if "ctx->vr[" in s else s     # the functions vmx_native_patch.py left alone
    s = re.sub(r"\b(vmx_v\w+\([^;]*), ctx->vscr\)", r"\1, 0u)", s)
    s = re.sub(r"&ctx->fpr\[(\d+)\]", r"&f\1_", s) if "ctx->fpr[" in s else s
    m = XORSELF.match(s)                              # x ^ x is a zero, not a read of x (which may be unset now)
    if m and m[2] == m[3]: s = "ppu_nv_spltisw(&%s, 0);" % m[1]
    m = XORSELFQ.match(s)
    if m and m[2] == m[3]: s = "ppu_nv_spltisw(&%s, 0);" % m[1]
    m = GSELF.match(s)
    if m and m[2] == m[3]: s = "%s = 0ULL;" % m[1]
    R, W, MW, pure = rw(s)
    if MW & ~W and any(x.search(s) for x in FULLD): W = MW
    t = re.sub(r"^(?:uint64_t|double|uint32_t) (?=_cs_|[rf]\d+_|cr_ |xer_ )", "", s)
    return ("op", t, R, W, MW, pure, sym(t), acc(t))
def seq(s):
    """a line (or a block's inside) as a tuple of statements, blocks opened up"""
    out = []
    for x in split(s.strip()):
        st = stm(x)
        if st[0] == "block": out += st[1]
        else: out.append(st)
    return tuple(out)
HEAD = re.compile(r"^void ((?:func|ppn)_[0-9A-Fa-f]+)\(ppu_context\* ctx\) \{")
def lines(body):
    """a function's lines as statements and labels"""
    out = []
    for l in body:
        l = l.strip()
        if "/*" in l:
            if l.startswith("/* trap: tw 31,") and l.endswith("*/;"): out.append(("trapmark",)); continue     # an unconditional trap, ignored by the lifter
            l = COMMENT.sub("", l).strip()
        if not l or l == ";": continue
        m = LAB.match(l)
        if m: out.append(("lab", m[1])); continue
        if l in ("uint32_t cr_ = 0;", "uint32_t xer_ = 0;"): out.append(("decl", l)); continue
        out += seq(l)
    return out
