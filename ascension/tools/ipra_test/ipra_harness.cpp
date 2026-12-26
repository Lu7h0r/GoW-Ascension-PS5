/* Old lift against new, one function at a time: every function of recomp-wb (O_func_X) and of recomp-ipra (N_func_X) runs on the
 * same random guest memory with stand-ins for everything it calls. What must agree:
 *   - the guest stores and the calls, in order; the new text may leave out loads, and 64-bit stack stores whose value is one a
 *     function only saves (an entry r14-r31, f14-f31, LR, r1, the TOC): a dropped slot
 *   - at a call, the registers the callee reads (ipra_solve.py's LIVE-IN, each function's own run proves it: see below)
 *   - at a return, the registers somebody wants back
 *   - guest memory at the end, dropped slots aside
 * and what makes it a proof of the contract rather than of the solver's opinion of it:
 *   - at entry every register outside LIVE-IN holds something else in the new run than in the old one
 *   - a stand-in leaves other values behind in the old and the new run in every register it may change and nobody is promised, and
 *     (new run) in every ctx slot it may have overwritten
 *   - after the old run every register the solver calls preserved must be back at its entry value
 *   - after the new run every ctx slot the solver calls untouched must be untouched
 * Trees (--tree): the same harness linked with the title's own objects, old and new, instead of the one-function copies (run.sh tree
 * renames their symbols with objcopy): a function runs with everything it calls. Indirect calls go to the real function where CTR holds one (between the
 * two, the contract of an indirect call is all that crosses), else to a stand-in. Every guest store of the machine code still
 * goes out of line and is compared in order; any 64-bit store below the entry r1 may be missing, or hold something else (a function with
 * variable arguments stores all eight registers, passed or not): what is read of it later still has to agree, as an address, a
 * condition, another store or a result. --elf maps the game's data.
 * Marked trees (--tree --strict, the objects of ipra_mark.py's two copies): both texts put the same mark into every register that is
 * looked at but was never set, and the old one's dropped saves are gone when their function is back. No allowance is left: every store
 * and every value has to be equal.
 * --count: instructions executed in the lifted code (single steps; --profile FILE: address and count) and time of the trials that ran to their end.
 * A mismatch is run once more with the old text not storing the slots the new one leaves out: when that settles it, the old text read
 * a save slot (on random data mostly by an index past the end of a local array); those functions are counted and listed by themselves.
 * usage: ipra_harness [--trials N] [--only ADDR[:TRIAL]] [--dump] [--shard i/n] [--kind func|ppn] [--list FILE] [--seconds N] [--limit MS]
 *                     [--tree --elf EBOOT.ELF [--ppn] [--strict]] [--count] [--keep]      (--ppn: the native PPU functions on; --keep: report
 *                     where the last run of the old text parts from the new one, not the first)
 */
#include "ppu_recomp.h"
#include <csetjmp>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/hw_breakpoint.h>
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <ucontext.h>
#include <unistd.h>
#include <algorithm>
#include <ctime>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
__attribute__((used, noinline)) static void h_first() { __asm__ volatile(""); }
#include <vector>

typedef void (*lf)(ppu_context*);
struct rset { uint32_t g, f, v, s; };                       /* s: 1 ctr, 2 lr */
struct contract { uint32_t addr; uint32_t kind; uint32_t flags; lf o, n; rset hin, sin, hrl, mod, cmod; };   /* flags: 1 taken, 2 piece, 4 never returns */
extern const contract h_fn[]; extern const uint32_t h_fn_count;
struct site { uint32_t fn; uint32_t kind; uint32_t index; uint32_t callee; rset need; };
extern const contract h_ind, h_hle, h_sys;
struct hookc { const char* name; rset in, mod, cmod; };
extern const hookc h_hook[]; extern const uint32_t h_hook_count;
extern const uint32_t h_noret_hle[4], h_noret_sys[4];

extern "C" {
uint8_t* vm_base;
uint32_t vm_inl_span, vm_st_span, vm_inl_hle = 0xFFFFFFFFu;
const unsigned char* g_ppu_stk_map;
int g_spu_coh_armed;
unsigned char g_spu_coh_bitmap[(1u << 22) + 16];
uint32_t g_wtrace_lo, g_wtrace_span;
int vm_inline_ok = 1, vm_store_inline_ok = 1;
uint32_t ppu_vm_size, ppu_hle_inject_base = 0xFFFF0000u;
uint32_t g_barrier_sync_watch;
__thread void (*g_trampoline_fn)(void*);
int g_ppn_on[256];
}
static bool g_tree; static int g_depth; static std::vector<uint32_t> g_opd, g_vt;     /* descriptors, words that point at one */
static std::unordered_map<uint32_t, std::vector<uint8_t>> g_image;                   /* the ELF's pages */
static const size_t VM_SIZE = (1ull << 32) + (1u << 20);
static std::vector<uint32_t> g_touched; static uint8_t* g_map; static uint64_t g_seed;
static sigjmp_buf g_jb; static volatile int g_in; static bool g_dump; static int g_new;
static uint64_t g_tb;

static inline uint64_t mix(uint64_t x) { x += 0x9E3779B97F4A7C15ull; x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull; x = (x ^ (x >> 27)) * 0x94D049BB133111EBull; return x ^ (x >> 31); }
static inline uint32_t gen32(uint64_t h)
{
    if (g_tree && (h >> 60) < 2 && !g_opd.empty()) return h >> 60 ? g_vt[(h >> 16) % g_vt.size()] : g_opd[(h >> 16) % g_opd.size()];
    switch (h & 15) {
    case 0: case 1: case 2: return 0;
    case 3: case 4: return (uint32_t)(h >> 8) & 15;
    case 5: return (uint32_t)(h >> 8) & 0xFF;
    case 6: case 7: case 8: case 9: return 0x00010000u + ((uint32_t)(h >> 16) & 0x0FFFFFF0u);
    case 10: return 0x3F800000u;
    case 11: { float f = (float)((int)((h >> 8) & 0xFFFF) - 32768) / 64.0f; uint32_t u; memcpy(&u, &f, 4); return u; }
    case 12: return 0xFFFFFFFFu;
    default: return (uint32_t)(h >> 20);
    }
}
static inline uint64_t gen64(uint64_t h) { return (h >> 60) == 0 ? 0xFFFFFFFF00000000ull | gen32(mix(h)) : gen32(h); }

struct event { uint32_t k; uint32_t a; uint64_t v; };       /* k: 0x4Dnn load, 0x57nn store, 1 call, 2 other */
struct trace { std::vector<event> ev; std::vector<ppu_context> cx, lf; std::vector<uint32_t> who; std::unordered_map<uint32_t, std::vector<uint8_t>> mem; int st; ppu_context in, out; };
static trace g_t[2]; static size_t g_budget = 6000;
/* the time limit waits while the recorder is at work (it allocates) */
static volatile int g_busy, g_late; static bool g_again;
struct busy { busy() { g_busy = g_busy + 1; } ~busy() { g_busy = g_busy - 1; if (!g_busy && g_late && g_in) { g_late = 0; g_in = 0; siglongjmp(g_jb, 3); } } };
static void* g_ra;              /* who stores (--dump) */
static ppu_context g_left;      /* the ctx as the last callee left it: what a call finds in a slot the new text did not write */
static void note(const ppu_context& c, uint32_t who) { busy b; trace& t = g_t[g_new]; t.cx.push_back(c); if (g_new) t.lf.push_back(g_left); t.who.push_back(who); }
static void push(uint32_t k, uint32_t a, uint64_t v)
{
    trace& t = g_t[g_new]; { busy b; t.ev.push_back({k, a, v}); }
    if (g_dump) { printf("  %s %04x %08x %llx @%p\n", g_new ? "new" : g_again ? "agn" : "old", k, a, (unsigned long long)v, g_ra); g_ra = nullptr; }
    if (t.ev.size() >= g_budget && g_in) { g_in = 0; siglongjmp(g_jb, 2); }
}
/* a leftover: a value nobody promised. It is recognisable, and differs between the two runs. */
static const uint64_t TAG = 0xBAD0ull << 48;
static inline uint64_t junk(uint64_t s, int r) { return TAG | ((uint64_t)(g_new ? 0xA : 0x5) << 44) | (mix(s ^ (r * 77 + g_new)) & 0x00000FFFFFFFFFFull); }
/* Which of two NaNs an operation hands on depends on the order the compiler puts its operands in: any NaN is as good as another. */
static uint64_t n_nan;
static inline bool nan32(uint32_t u) { return (u & 0x7FFFFFFFu) > 0x7F800000u; }
static inline bool nan64(uint64_t u) { return (u & 0x7FFFFFFFFFFFFFFFull) > 0x7FF0000000000000ull; }
static inline bool eq32(uint32_t a, uint32_t b) { if (a == b) return true; if (nan32(a) && nan32(b)) { n_nan++; return true; } return false; }
static inline bool eq64(uint64_t a, uint64_t b) { return a == b || (nan64(a) && nan64(b)) || (eq32((uint32_t)a, (uint32_t)b) && eq32((uint32_t)(a >> 32), (uint32_t)(b >> 32))); }
static inline uint8_t lane(const uint8_t* p, uint32_t i, uint32_t n)      /* byte i of a stored run, NaN words made one */
{
    uint32_t q = i & ~3u; if (q + 4 > n) return p[i]; uint32_t u; memcpy(&u, p + q, 4); u = __builtin_bswap32(u);
    return nan32(u) ? (uint8_t)(0x7FC00000u >> (24 - 8 * (i & 3))) : p[i];
}
static bool g_strict;           /* the marked texts (ipra_mark.py): both runs hold the same marks, so everything has to be equal */
static inline bool isjunk(uint64_t v) { return (v >> 48) == 0xBAD0 && !g_strict; }
static void put(ppu_context* c, int r, uint64_t v, uint64_t v2) { if (r < 32) c->gpr[r] = v; else if (r < 64) memcpy(&c->fpr[r - 32], &v, 8); else if (r < 96) { c->vr[r - 64].d[0] = v; c->vr[r - 64].d[1] = v2; } else if (r == 96) c->ctr = v; else c->lr = v; }
static void get(const ppu_context* c, int r, uint64_t* a, uint64_t* b) { *b = 0; if (r < 32) *a = c->gpr[r]; else if (r < 64) memcpy(a, &c->fpr[r - 32], 8); else if (r < 96) { *a = c->vr[r - 64].d[0]; *b = c->vr[r - 64].d[1]; } else *a = r == 96 ? c->ctr : c->lr; }
static inline bool in(const rset& s, int r) { return ((r < 32 ? s.g : r < 64 ? s.f : r < 96 ? s.v : s.s) >> (r & 31)) & 1; }
static void good(ppu_context* c, int r, uint64_t s)
{
    s = mix(s ^ r * 1234567ull); uint64_t v = gen64(s), v2 = 0;
    if (r == 3 && (s >> 50 & 3) == 0) v = s >> 40 & 1;
    if (r >= 32 && r < 64) { double d = (double)(int32_t)(s >> 40) / 256.0; memcpy(&v, &d, 8); }
    if (r >= 64 && r < 96) { uint32_t w[4]; for (int i = 0; i < 4; i++) w[i] = gen32(s = mix(s)); memcpy(&v, w, 8); memcpy(&v2, w + 2, 8); }
    put(c, r, v, v2);
}
static const contract* find(uint32_t a, uint32_t kind)
{
    static std::unordered_map<uint64_t, const contract*> m;
    if (m.empty()) for (uint32_t i = 0; i < h_fn_count; i++) m[(uint64_t)h_fn[i].kind << 32 | h_fn[i].addr] = &h_fn[i];
    auto it = m.find((uint64_t)kind << 32 | a); return it == m.end() ? nullptr : it->second;
}
static uint64_t n_real, n_sync; static uint32_t g_low; static rset g_other;
static void effect(ppu_context* c, const contract& k, uint32_t id)
{
    trace& t = g_t[g_new]; note(*c, id); push(1, id, t.cx.size() - 1);
    if (k.flags & 4) { g_in = 0; siglongjmp(g_jb, 5); }
    uint64_t s = mix(g_seed ^ t.cx.size() * 0x100000001B3ull ^ id);
    for (int r = 0; r < 98; r++) {
        if (r == 2) continue;
        if (g_new && in(k.mod, r) && !in(k.cmod, r)) (r < 32 ? g_other.g : r < 64 ? g_other.f : r < 96 ? g_other.v : g_other.s) |= 1u << (r & 31);
        if (in(k.mod, r)) { if (in(k.hrl, r)) good(c, r, s); else put(c, r, junk(s, r), junk(s + 1, r)); }
        else if (g_new && in(k.cmod, r) && !in(k.hrl, r)) put(c, r, junk(s, r), junk(s + 1, r));
    }
    s = mix(s); c->cr = (c->cr & 0x00FFF000u) | ((uint32_t)s & 0xFF000FFFu); c->xer = (c->xer & ~0x20000000u) | ((uint32_t)(s >> 32) & 0x20000000u);
    if (g_tree && (id >> 24 == 0xF4 || id >> 24 == 0xF5)) {                 /* the system's answers through pointers to the caller's locals */
        for (int r = 3; r < 6; r++) { uint64_t a, b; get(&t.cx.back(), r, &a, &b); uint32_t e = (uint32_t)a; if (!isjunk(a) && !(e & 3) && e >= g_low && e < 0x0D020000u) { (vm_write32)(e, (uint32_t)mix(s + r)); if (!(e & 7)) (vm_write32)(e + 4, (uint32_t)mix(s + r + 9)); } }
    } else if ((s >> 8 & 3) == 0 && in(k.hin, 3)) {          /* an out parameter */
        uint64_t a, b; get(&t.cx.back(), 3, &a, &b); uint32_t e = (uint32_t)a & ~3u;
        if (!isjunk(a) && e >= 0x10000u) (vm_write32)(e, (uint32_t)mix(s));
    }
    if (g_new) g_left = *c;
}
extern "C" void h_call(uint32_t addr, uint32_t kind, ppu_context* c)
{
    const contract* k = find(addr, kind); if (!k) { printf("no contract for %08X\n", addr); abort(); }
    effect(c, *k, addr);
}
/* ---- guest memory ---- */
static void first(uint32_t pg, uint8_t* p)                  /* what a page holds before anybody writes to it */
{
    uint64_t base = (uint64_t)pg << 12;
    for (int i = 0; i < 4096; i += 4) { uint32_t v = __builtin_bswap32(gen32(mix((base + i) ^ g_seed))); memcpy(p + i, &v, 4); }
    if (g_tree && pg == 0xA02) memset(p + 0x68, 0, 8);       /* bss: the allocation trace (func_004F6B5C) is off */
    auto im = g_image.find(pg); if (im != g_image.end()) memcpy(p, im->second.data(), 4096);
}
static void fill(uint32_t pg)
{
    uint8_t* p = vm_base + ((uint64_t)pg << 12); mprotect(p, 4096, PROT_READ | PROT_WRITE); first(pg, p);
    g_map[pg] = 1; g_touched.push_back(pg);
}
static void reset()
{
    for (uint32_t pg : g_touched) { uint8_t* p = vm_base + ((uint64_t)pg << 12); madvise(p, 4096, MADV_DONTNEED); mprotect(p, 4096, PROT_NONE); g_map[pg] = 0; }
    g_touched.clear();
}
/* SSE4a's EXTRQ and INSERTQ: the console's processor has them, this one may not */
static bool sse4a(ucontext_t* u)
{
    const uint8_t* p = (const uint8_t*)u->uc_mcontext.gregs[REG_RIP]; const uint8_t* q = p; uint8_t pre = *q++, rex = 0;
    if (pre != 0xF2 && pre != 0x66) return false;
    if ((*q & 0xF0) == 0x40) rex = *q++;
    if (q[0] != 0x0F || (q[1] != 0x78 && q[1] != 0x79) || q[2] >> 6 != 3) return false;
    int reg = (q[2] >> 3 & 7) | (rex & 4) << 1, rm = (q[2] & 7) | (rex & 1) << 3; bool imm = q[1] == 0x78; if (imm && pre == 0x66) reg = rm;
    auto x = [&](int n) { return (uint64_t*)&u->uc_mcontext.fpregs->_xmm[n]; }; uint64_t src[2]; memcpy(src, x(rm), 16);
    uint32_t len, at; if (imm) { len = q[3]; at = q[4]; } else { uint64_t c = pre == 0x66 ? src[0] : src[1]; len = (uint32_t)c; at = (uint32_t)(c >> 8); }
    len &= 63; at &= 63; uint64_t m = len ? (1ull << len) - 1 : ~0ull; uint64_t* d = x(reg);
    if (pre == 0x66) *d = *d >> at & m; else *d = (*d & ~(m << at)) | (src[0] & m) << at;
    u->uc_mcontext.gregs[REG_RIP] += q + (imm ? 5 : 3) - p; return true;
}
static void on_signal(int sig, siginfo_t* si, void* u)
{
    if (sig == SIGILL && sse4a((ucontext_t*)u)) return;
    uintptr_t a = (uintptr_t)si->si_addr;
    if (sig == SIGSEGV && a >= (uintptr_t)vm_base && a < (uintptr_t)vm_base + VM_SIZE) { uint32_t pg = (uint32_t)((a - (uintptr_t)vm_base) >> 12); if (!g_map[pg]) { fill(pg); return; } }
    if (sig == SIGALRM && g_busy) { g_late = 1; return; }
    if (sig == SIGSEGV && g_in && !(a >= (uintptr_t)vm_base && a < (uintptr_t)vm_base + VM_SIZE)) { g_in = 0; siglongjmp(g_jb, 7); }     /* the host stack: a guest recursion without an end */
    if (g_dump) printf("  signal %d at %p\n", sig, (void*)((ucontext_t*)u)->uc_mcontext.gregs[REG_RIP]);
    if (g_in) { g_in = 0; siglongjmp(g_jb, sig == SIGALRM ? 3 : sig == SIGILL ? 6 : 4); }
    signal(sig, SIG_DFL); raise(sig);
}
static bool g_keep, g_watch; static uint64_t n_wild, n_slow, n_out, n_ok, n_cut, n_time, n_bad, n_left, n_junkarg, n_calls, n_drop, n_soft; static std::unordered_map<std::string, uint64_t> g_soft;
static std::unordered_set<uint64_t> g_saved, g_savedv; static uint32_t g_top;
static bool skippable(const event& e)
{
    if (g_strict) return false;                               /* (the marked old text's dropped saves are no events) */
    if (g_tree && (e.k == 0x5740 || e.k == 0x5752) && e.a >= 0x0C800000u && e.a < g_top) return true;
    if (e.k == 0x5752) return g_savedv.count(e.v) != 0;
    return (e.k & 0xFF00) == 0x4D00 || (e.k == 0x5740 && (e.a - 0x0C800000u) < 0x01000000u && (g_saved.count(e.v) || (e.v - 0x0C800000u) < 0x01000000u));
}
/* the old run again without the stores the new one left out (by their place in the order of events): is what the save slots held all that parts the two? */
static std::unordered_set<size_t> g_skip; static size_t g_reach; static uint64_t n_slot, n_rounds; static std::unordered_set<uint32_t> g_slotfn;
static bool withheld() { return g_again && g_skip.count(g_t[0].ev.size() - 1); }
#define RD(N, T, BS) extern "C" T (vm_read##N)(uint64_t a) { uint32_t e = (uint32_t)a; T v; memcpy(&v, vm_base + e, N / 8); v = BS(v); push(0x4D00 + N, e, v); return v; }
#define WR(N, T, BS) extern "C" void (vm_write##N)(uint64_t a, T v) { uint32_t e = (uint32_t)a; g_ra = __builtin_return_address(0); push(0x5700 + N, e, v); if (withheld()) return; v = BS(v); memcpy(vm_base + e, &v, N / 8); }
#define ID(x) (x)
RD(8, uint8_t, ID) RD(16, uint16_t, __builtin_bswap16) RD(32, uint32_t, __builtin_bswap32) RD(64, uint64_t, __builtin_bswap64)
WR(8, uint8_t, ID) WR(16, uint16_t, __builtin_bswap16) WR(32, uint32_t, __builtin_bswap32) WR(64, uint64_t, __builtin_bswap64)
extern "C" void vm_st_raw_slow(uint32_t ea, const void* src, uint32_t n)
{
    uint64_t h = n; if (src) for (uint32_t i = 0; i < n; i++) h = mix(h ^ lane((const uint8_t*)src, i, n) ^ i);
    uint64_t j = 0; if (src && n >= 8) { memcpy(&j, src, 8); if (isjunk(j)) h = j; }
    if (g_dump && src && n == 16) { uint32_t w[4]; memcpy(w, src, 16); printf("  %s vector %08x: %08x %08x %08x %08x\n", g_new ? "new" : "old", ea, __builtin_bswap32(w[0]), __builtin_bswap32(w[1]), __builtin_bswap32(w[2]), __builtin_bswap32(w[3])); }
    g_ra = __builtin_return_address(0); push(0x5752, ea, h); if (withheld()) return; if (src) memcpy(vm_base + ea, src, n); else memset(vm_base + ea, 0, n);
}
extern "C" int ppu_stwcx32(uint64_t ad, uint32_t x, uint32_t v) { uint32_t e = (uint32_t)ad, c; memcpy(&c, vm_base + e, 4); int ok = c == x; if (ok) memcpy(vm_base + e, &v, 4); push(2, e, ((uint64_t)x << 32) ^ v ^ ok); return ok; }
extern "C" int ppu_stdcx64(uint64_t ad, uint64_t x, uint64_t v) { uint32_t e = (uint32_t)ad; uint64_t c; memcpy(&c, vm_base + e, 8); int ok = c == x; if (ok) memcpy(vm_base + e, &v, 8); push(2, e, x ^ mix(v) ^ ok); return ok; }
extern "C" uint64_t ppu_timebase_now(void) { g_tb += 1000; return g_tb; }
extern "C" void lv2_syscall(ppu_context* c) { contract k = h_sys; uint64_t n = c->gpr[11]; for (uint32_t x : h_noret_sys) if (x && n == x) k.flags |= 4;
    if (g_tree && n == 0x3DC && c->gpr[3] == 4 && c->gpr[4] == 0) k.flags |= 4;      /* abort() writes its callers' return addresses to the tty (func_004FA08C): the trial ends here */
    effect(c, k, 0xF5000000u | ((uint32_t)n & 0xFFFFFF)); }
static void leftovers(ppu_context* c, const contract& k, uint64_t s, bool before)
{
    for (int r = 0; r < 98; r++) {
        if (r == 2 || r == 1 || r == 13) continue;
        if (before ? !in(k.hin, r) && !in(k.sin, r) && (g_new || in(k.mod, r)) : !in(k.hrl, r) && (in(k.mod, r) || (g_new && in(k.cmod, r)))) put(c, r, junk(s, r), junk(s + 1, r));
    }
}
extern "C" void ps3_indirect_call(ppu_context* c)
{
    const contract* t = g_tree && g_depth < 24 && (c->ctr & 3) == 0 ? find((uint32_t)c->ctr, 0) : nullptr;
    if (!t || !(t->flags & 1)) { effect(c, h_ind, 0xF1000000u); return; }
    trace& q = g_t[g_new]; note(*c, 0xF1000000u); push(1, 0xF1000000u, q.cx.size() - 1);
    uint64_t s = mix(g_seed ^ q.cx.size() * 0x9E3779B1ull); leftovers(c, h_ind, s, true); g_depth++; n_real++;
    if (g_new && g_t[0].cx.size() >= q.cx.size() && g_t[0].who[q.cx.size() - 1] == 0xF1000000u) {       /* a random target may take arguments its caller never meant to pass: the same leftovers for both */
        const ppu_context& o = g_t[0].cx[q.cx.size() - 1];
        for (int r = 0; r < 98; r++) if (in(h_ind.sin, r)) { uint64_t a, b, x, y; get(&o, r, &a, &b); get(c, r, &x, &y); if ((a != x || b != y) && !isjunk(a) && !g_strict) { put(c, r, a, b); n_sync++; } }
    }
    (g_new ? t->n : t->o)(c);
    g_depth--; leftovers(c, h_ind, mix(s), false); if (g_new) g_left = *c;
}
extern "C" void ps3_hle_call(unsigned int nid, ppu_context* c) { contract k = h_hle; for (uint32_t x : h_noret_hle) if (x && nid == x) k.flags |= 4; effect(c, k, 0xF4000000u ^ nid >> 8); }
static int hook(const char* n, ppu_context* c)
{
    for (uint32_t i = 0; i < h_hook_count; i++) if (!strcmp(h_hook[i].name, n)) {
        contract k = {}; k.hin = h_hook[i].in; k.mod = k.hrl = h_hook[i].mod; k.cmod = h_hook[i].cmod; uint32_t cr = c->cr, xer = c->xer; k.hin.g &= ~8u;
        effect(c, k, 0xF6000000u | i); c->cr = cr; c->xer = xer; return (int)(mix(g_seed ^ g_t[g_new].cx.size() * 91) & 1);
    }
    printf("no hook %s\n", n); abort();
}
extern "C" int ppu_vram_guard(ppu_context* c, int) { return hook("ppu_vram_guard", c); }
extern "C" int ppu_vram_trap(ppu_context* c, int) { return hook("ppu_vram_trap", c); }
extern "C" int ppu_vram_shrink_check(ppu_context* c) { return hook("ppu_vram_shrink_check", c); }
extern "C" void ppu_vram_desc_check(ppu_context* c) { hook("ppu_vram_desc_check", c); }
extern "C" int ppu_zprepass_skip(ppu_context* c) { return hook("ppu_zprepass_skip", c); }
extern "C" void ppu_texstream_budget(ppu_context* c) { hook("ppu_texstream_budget", c); }
extern "C" void ppu_game_log(ppu_context* c) { hook("ppu_game_log", c); }
extern "C" void ppu_spin_backoff(int site) { push(2, 0x5917, site); }
extern "C" void ppu_spin_done(int site) { push(2, 0x5918, site); }
extern "C" void ppu_vram_plan_put(uint32_t base, uint32_t off, uint32_t w0, uint32_t w1, uint32_t w2) { push(2, 0x9A0, base ^ ((uint64_t)off << 32) ^ mix(w0 ^ ((uint64_t)w1 << 32)) ^ mix(w2)); }
extern "C" uint32_t ppu_vram_plan_batch(uint32_t n) { push(2, 0x9A1, n); return n > 32 ? 32 : n; }
extern "C" uint32_t ppu_vram_plan_consume(void) { push(2, 0x9A2, 0); return 0; }

/* ---- trials ---- */
static const char* rn(int r) { static char b[4][8]; static int i; i = (i + 1) & 3; if (r < 96) snprintf(b[i], 8, "%c%d", "rfv"[r >> 5], r & 31); else snprintf(b[i], 8, r == 96 ? "ctr" : "lr"); return b[i]; }
static int g_count; static double g_ns; static int g_limit = 200000;
struct pi_word { uint32_t at; uint64_t was; }; extern pi_word pi_log[] __attribute__((weak)); extern unsigned pi_n __attribute__((weak)), pi_seq __attribute__((weak)), pi_omit __attribute__((weak)), pi_from __attribute__((weak)); extern uint32_t pi_last __attribute__((weak)); extern void* pi_who __attribute__((weak));                  /* the marked old text's log of dropped saves */
static void run(const contract& k, uint64_t seed, int nw)
{
    if (&pi_n) pi_n = 0, pi_seq = 0;
    g_new = nw; trace& t = g_t[nw]; t.ev.clear(); t.cx.clear(); t.lf.clear(); t.who.clear(); t.mem.clear();
    static ppu_context c; memset(&c, 0, sizeof c); g_seed = mix(seed); g_tb = 0;
    for (int r = 0; r < 98; r++) good(&c, r, seed ^ 0xC7C7);
    c.gpr[1] = 0x0D010000u + ((mix(seed) >> 20) & 0xFFF0u); c.gpr[2] = 0x0081EF60u; c.gpr[13] = 0x0C007000u; c.lr = 0x00012340u; c.ctr &= 0x1F;
    uint64_t s = mix(seed ^ 5); c.cr = (uint32_t)s; c.xer = (uint32_t)(s >> 32) & 0x20000000u; c.thread_id = 0x1000;
    if (nw) for (int r = 0; r < 98; r++) if (!in(k.hin, r) && !in(k.sin, r) && r != 2) put(&c, r, junk(seed, r), junk(seed + 1, r));
    t.in = g_left = c; g_low = (uint32_t)c.gpr[1] - 0x8000u; g_depth = 0; if (nw) g_other = {}; g_late = 0; g_busy = 0;
    struct itimerval it = {}; it.it_value.tv_usec = g_limit; setitimer(ITIMER_REAL, &it, nullptr);
    int st = sigsetjmp(g_jb, 1);
    if (!st) {
        lf f = nw ? k.n : k.o; g_in = 1;
        if (g_count == 1) { __asm__ volatile("pushfq; orq $0x100,(%%rsp); popfq" ::: "memory", "cc"); f(&c); __asm__ volatile("pushfq; andq $~0x100,(%%rsp); popfq" ::: "memory", "cc"); }
        else if (g_count == 2) { ppu_context in = c; f(&c); c = in; auto a = __builtin_ia32_rdtsc(); f(&c); g_ns = (double)(__builtin_ia32_rdtsc() - a); }      /* the pages are there the second time */
        else f(&c);
        g_in = 0; st = 1; if (&pi_n) while (pi_n) { const pi_word& w = pi_log[--pi_n & 0xFFFFF]; memcpy(vm_base + w.at, &w.was, 8); } }
    struct itimerval z = {}; setitimer(ITIMER_REAL, &z, nullptr);
    if (g_dump) for (int r = 0; r < 98; r++) { uint64_t a, b, x, y; get(&t.in, r, &a, &b); get(&c, r, &x, &y); printf("  %s ctx %s %llx %llx -> %llx %llx\n", nw ? "new" : "old", rn(r), (unsigned long long)a, (unsigned long long)b, (unsigned long long)x, (unsigned long long)y); }
    t.st = st; t.out = c;
    for (uint32_t pg : g_touched) { auto& v = t.mem[pg]; v.resize(4096); memcpy(v.data(), vm_base + ((uint64_t)pg << 12), 4096); }
    reset();
}
static bool same_ctx(const ppu_context& o, const ppu_context& n, const rset& s, const char* what, uint32_t fn, uint32_t who, bool soft, bool say, const ppu_context& left)
{
    bool ok = true;
    for (int r = 0; r < 98; r++) if (in(s, r) && r != 2) {
        uint64_t a, b, x, y, x0, y0; get(&o, r, &a, &b); get(&n, r, &x, &y);
        if (a == x && b == y) continue;
        if (r >= 32 && r < 64 && eq64(a, x)) continue;
        if (r >= 64 && r < 96 && eq64(__builtin_bswap64(a), __builtin_bswap64(x)) && eq64(__builtin_bswap64(b), __builtin_bswap64(y))) continue;
        if (isjunk(a) || isjunk(b) || (soft && !g_strict && (isjunk(x) || g_tree || (get(&left, r, &x0, &y0), x0 == x && y0 == y)))) { if (isjunk(a) || isjunk(b)) { if (!soft) { n_junkarg++; g_soft[std::string("leftover ") + rn(r) + (who ? " at a call" : " at a return")]++; } } else { n_soft++; g_soft[std::string(rn(r)) + (who >= 0xF1000000u ? " ind" : " dir")]++; } continue; }
        if (say) printf("%08X: %s %08X: %s old %llx %llx new %llx %llx\n", fn, what, who, rn(r), (unsigned long long)a, (unsigned long long)b, (unsigned long long)x, (unsigned long long)y); ok = false;
    }
    if ((o.cr ^ n.cr) & 0x00FFF000u) { if (say) printf("%08X: %s %08X: cr old %08x new %08x\n", fn, what, who, o.cr, n.cr); ok = false; }
    return ok;
}
/* a hardware watchpoint: who touches this word? */
static void* g_seen[64]; static unsigned g_nseen;
static void on_watch(int, siginfo_t*, void* u) { void* pc = (void*)((ucontext_t*)u)->uc_mcontext.gregs[REG_RIP]; if ((uintptr_t)pc >> 40) pc = *(void**)((ucontext_t*)u)->uc_mcontext.gregs[REG_RSP];   /* (libc: its caller) */ if (!g_nseen || g_seen[(g_nseen - 1) % 64] != pc) g_seen[g_nseen++ % 64] = pc; }   /* the last 64 */
static void watch(uint32_t slot, const std::function<void()>& f)
{
    struct sigaction sa = {}, was; sa.sa_sigaction = on_watch; sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER | SA_RESTART; sigaction(SIGUSR2, &sa, &was);
    perf_event_attr a = {}; a.type = PERF_TYPE_BREAKPOINT; a.size = sizeof a; a.bp_type = HW_BREAKPOINT_RW; a.bp_addr = (uintptr_t)vm_base + (slot & ~7u); a.bp_len = HW_BREAKPOINT_LEN_8; a.sample_period = 1; a.exclude_kernel = 1; a.exclude_hv = 1; a.disabled = 1;
    int fd[2]; g_nseen = 0;
    for (int h = 0; h < 2; h++, a.bp_addr += 8) {              /* (a saved vector has two halves) */
        fd[h] = (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0); if (fd[h] < 0) { perror("   watchpoint"); return; }
        fcntl(fd[h], F_SETFL, O_ASYNC); fcntl(fd[h], F_SETSIG, SIGUSR2); f_owner_ex o = {F_OWNER_TID, (int)syscall(SYS_gettid)}; fcntl(fd[h], F_SETOWN_EX, &o); ioctl(fd[h], PERF_EVENT_IOC_ENABLE, 0); }
    f(); for (int x : fd) ioctl(x, PERF_EVENT_IOC_DISABLE, 0), close(x);
    sigaction(SIGUSR2, &was, nullptr);
    printf("   touched at"); for (unsigned i = g_nseen > 64 ? g_nseen - 64 : 0; i < g_nseen; i++) printf(" %p", g_seen[i % 64]); printf("\n");
}
static bool judge(const contract& k, uint64_t seed, bool say);
static bool check(const contract& k, uint64_t seed)
{
    g_again = false; g_skip.clear(); run(k, seed, 0); run(k, seed, 1); if (judge(k, seed, false)) return true;
    if (g_strict && &pi_omit) {             /* which of the dropped saves does somebody read? */
        trace was = g_t[0]; const size_t at = g_reach;            /* (without its saves the old text cannot restore either: enough when the two part later) */
        auto ok = [&](unsigned n) { pi_omit = n; run(k, seed, 0); bool r = judge(k, seed, false) || g_reach > at; pi_omit = 0; return r; }; run(k, seed, 0); unsigned hi = pi_seq, lo = 0;
        bool found = hi && ok(hi); const unsigned all = hi; if (found) while (hi - lo > 1) { unsigned m = (lo + hi) / 2; if (ok(m)) hi = m; else lo = m; }
        for (unsigned n = 0; !found && n < all && n < 4000; n++) { pi_from = n; if (ok(n + 1)) { found = true; hi = n + 1; } }      /* one by one */
        if (found) { ok(hi); pi_from = 0;
            printf("%08X: a dropped save is read: slot %08x (entry r1%+d), number %u, saved at %p\n", k.addr, pi_last, (int)(pi_last - (uint32_t)g_t[0].in.gpr[1]), hi, pi_who);
            if (g_watch) { const uint32_t sl = pi_last; watch(sl, [&] { run(k, seed, 0); }); } }
        pi_from = 0; g_t[0] = was; return judge(k, seed, true);
    }
    bool d = g_dump, same = false; trace was = g_t[0]; g_again = true; size_t reach = g_reach, stuck = 0;
    for (int round = 0; round < 60 && !g_skip.empty() && !same; round++) {
        if (d) printf("AGAIN: %zu stores withheld in the first %zu events\n", g_skip.size(), g_reach);
        size_t had = g_skip.size(); run(k, seed, 0); n_rounds++; same = judge(k, seed, false);
        if (!same) { if (g_reach <= reach && g_skip.size() == had) break; if (g_reach <= reach && ++stuck > 3) break; reach = std::max(reach, g_reach); }
    }
    if (d && !same) judge(k, seed, true);
    g_again = false; g_dump = d;
    if (same) { n_slot++; if (g_slotfn.insert(k.addr).second) printf("%08X: the old text reads a save slot (trial seed %llx)\n", k.addr, (unsigned long long)seed); return true; }
    if (g_keep) return judge(k, seed, true);
    g_t[0] = was; return judge(k, seed, true);
}
#define printf(...) (say ? printf(__VA_ARGS__) : 0)
static bool judge(const contract& k, uint64_t seed, bool say)
{
    trace &O = g_t[0], &N = g_t[1];
    if (O.st == 3 || N.st == 3 || O.st == 7 || N.st == 7) { n_time++; return true; }
    /* a switch on random data that is in no jump table: the old text's default case calls it, the new one stops there */
    if (N.st == 6 && !O.who.empty() && O.who.back() == 0xF1000000u && O.cx.size() == N.cx.size() + 1) { while (O.ev.size() && !(O.ev.back().k == 1 && O.ev.back().a == 0xF1000000u)) O.ev.pop_back(); O.ev.pop_back(); O.cx.pop_back(); O.who.pop_back(); O.st = 2; N.st = 2; n_out++; }
    g_top = (uint32_t)O.in.gpr[1] + 0x40; auto &saved = g_saved, &savedv = g_savedv; saved.clear(); savedv.clear(); for (int r = 14; r < 32; r++) { saved.insert(O.in.gpr[r]); uint64_t u; memcpy(&u, &O.in.fpr[r], 8); saved.insert(u); }
    for (int q = 20; q < 32; q++) for (int form = 0; form < 3; form++) {
        uint8_t x[16], y[16]; memcpy(x, &O.in.vr[q], 16); for (int b = 0; b < 16; b++) y[b] = x[form == 0 ? b : form == 1 ? 15 - b : (b & ~3) + 3 - (b & 3)];
        uint64_t h = 16; for (int b = 0; b < 16; b++) h = mix(h ^ lane(y, b, 16) ^ b); savedv.insert(h);
    }
    saved.insert(O.in.lr); saved.insert(0x0081EF60u); saved.insert(O.in.gpr[1]);
    bool cut = O.st == 2 || N.st == 2, ok = true; uint32_t fn = k.addr;
    std::unordered_set<uint32_t> D; size_t i = 0, j = 0; size_t calls = 0;
    auto same = [&](const event& a, const event& b) { return a.k == b.k && a.a == b.a && (a.v == b.v || (a.k == 0x5720 && eq32((uint32_t)a.v, (uint32_t)b.v)) || (a.k == 0x5740 && nan64(a.v) && nan64(b.v)) || isjunk(a.v) || (g_tree && !g_strict && (a.k == 0x5740 || a.k == 0x5752) && (isjunk(b.v) || (a.a >= 0x0C800000u && a.a < g_top))) || (a.k < 0x5740 && (a.k & 0xFF00) == 0x4D00)); };
    /* a save that is gone and then a store that stayed, both at the same place: the one with the same value is the one to take */
    auto later = [&](size_t q, const event& e) { if (e.k < 0x5740 || O.ev[q].v == e.v) return false; for (size_t c = 0; c < 40 && q < O.ev.size() && skippable(O.ev[q]); c++, q++) if (O.ev[q].k == e.k && O.ev[q].a == e.a && O.ev[q].v == e.v) return true; return false; };
    /* greedy, then exact */
    std::vector<uint8_t> take(O.ev.size(), 0);
    for (i = 0; i < O.ev.size() && j < N.ev.size(); i++) { if (same(O.ev[i], N.ev[j]) && !(g_tree && later(i, N.ev[j]))) { take[i] = 1; j++; } else if (!skippable(O.ev[i])) break; }
    bool done = j == N.ev.size(); for (size_t q = i; done && q < O.ev.size() && N.st != 2; q++) if (!skippable(O.ev[q])) done = false;
    if (O.st == 2 && i == O.ev.size()) done = true;             /* cut short: whatever the other one did after that */
    if (!done && O.ev.size() <= 6000 && N.ev.size() <= 6000) {
        size_t m = O.ev.size(), n = N.ev.size(); std::vector<std::vector<bool>> R(m + 1, std::vector<bool>(n + 1)); R[m][n] = true;
        if (O.st == 2) for (size_t b = 0; b <= n; b++) R[m][b] = true;             /* cut short: whatever the other one did after that */
        n_slow++;
        for (size_t a = m; a-- > 0;) for (size_t b = 0; b <= n; b++) R[a][b] = (N.st == 2 && b == n) || (skippable(O.ev[a]) && R[a + 1][b]) || (b < n && same(O.ev[a], N.ev[b]) && R[a + 1][b + 1]);
        if (R[0][0]) { std::fill(take.begin(), take.end(), 0); j = 0; for (i = 0; i < m; i++) if (N.st == 2 && j == n) break; else if (j < n && same(O.ev[i], N.ev[j]) && R[i + 1][j + 1]) { take[i] = 1; j++; } done = true; }
    }
    if (!say) { g_reach = i; g_skip.clear(); for (size_t q = 0; q < i && q < O.ev.size(); q++) if ((O.ev[q].k == 0x5740 || O.ev[q].k == 0x5752) && !take[q]) g_skip.insert(q); }
    if (!done) {
        bool pre = cut && (j == N.ev.size() || i == O.ev.size() || (N.st == 2 || O.st == 2) ) && (i >= O.ev.size() || j >= N.ev.size());
        if (!pre && O.ev.size() <= 6000 && N.ev.size() <= 6000) {     /* the furthest the two can be walked together */
            size_t m = O.ev.size(), n = N.ev.size(); std::vector<uint8_t> F(n + 1), H(n + 1); F[0] = 1; size_t bi = 0, bj = 0;
            for (size_t a = 0; a <= m; a++) { std::fill(H.begin(), H.end(), 0); bool any = false; for (size_t b = 0; b <= n; b++) if (F[b]) { any = true; if (a + b >= bi + bj) { bi = a; bj = b; } if (a < m && skippable(O.ev[a])) H[b] = 1; if (a < m && b < n && same(O.ev[a], N.ev[b])) H[b + 1] = 1; } if (!any) break; F.swap(H); }
            i = bi; j = bj;
        }
        /* the guest's stack pointer went somewhere else (an alloca of a random size): from there on nothing tells a save slot from data */
        if (!pre && g_tree) for (size_t q = 0; q < i && q < O.ev.size(); q++) { const event& e = O.ev[q]; if (e.k == 0x5740 && (e.a < 0x0C800000u || e.a >= 0x0D020000u) && e.v >= 0x0C800000u && e.v < 0x0D020000u) { n_wild++; return true; } }
        if (!pre) { printf("%08X: events part at old %zu/%zu", fn, i, O.ev.size()); if (i < O.ev.size()) printf(" (%x %08x %llx)", O.ev[i].k, O.ev[i].a, (unsigned long long)O.ev[i].v);
            printf(" new %zu/%zu", j, N.ev.size()); if (j < N.ev.size()) printf(" (%x %08x %llx)", N.ev[j].k, N.ev[j].a, (unsigned long long)N.ev[j].v); printf(" st %d %d\n", O.st, N.st);
            /* the first load of the old run that finds something in a slot the new one never wrote */
            std::unordered_map<uint32_t, size_t> S; for (size_t q = 0; q < i; q++) { const event& e = O.ev[q]; int z = (e.k & 0xFF00) == 0x5700 ? e.k == 0x5752 ? 16 : (e.k & 0xFF) / 8 : 0; bool sv = z >= 8 && skippable(e);
                for (int b = 0; b < z; b++) if (sv) S[e.a + b] = q; else S.erase(e.a + b);
                if ((e.k & 0xFF00) == 0x4D00) { auto w = S.find(e.a); if (w != S.end()) { printf("      a save slot is read: entry r1%+d (stored at entry r1%+d)\n", (int)(e.a - (uint32_t)O.in.gpr[1]), (int)(O.ev[w->second].a - (uint32_t)O.in.gpr[1])); break; } } }
            return false; }
    }
    if (!cut && O.st != N.st) { printf("%08X: status old %d new %d\n", fn, O.st, N.st); return false; }
    for (size_t q = 0; q < i && q < O.ev.size(); q++) if (!take[q] && (O.ev[q].k == 0x5740 || O.ev[q].k == 0x5752)) { n_drop++; for (int b = 0; b < (O.ev[q].k == 0x5740 ? 8 : 16); b++) D.insert(O.ev[q].a + b); }
    if (done) for (size_t q = i; q < O.ev.size(); q++) if (!take[q] && (O.ev[q].k == 0x5740 || O.ev[q].k == 0x5752)) { n_drop++; for (int b = 0; b < (O.ev[q].k == 0x5740 ? 8 : 16); b++) D.insert(O.ev[q].a + b); }
    calls = std::min(O.cx.size(), N.cx.size());
    for (size_t q = 0; q < calls; q++) {
        uint32_t w = O.who[q]; if (N.who[q] != w) break;
        const contract* c = w == 0xF1000000u && O.cx[q].ctr == N.cx[q].ctr ? &h_ind : w >= 0xF0000000u ? (w >> 24 == 0xF1 ? &h_ind : w >> 24 == 0xF4 ? &h_hle : w >> 24 == 0xF5 ? &h_sys : nullptr) : find(w & 0x0FFFFFFFu, w >> 28);
        if (c) { ok &= same_ctx(O.cx[q], N.cx[q], c->hin, "call", fn, w, false, say, N.lf[q]); ok &= same_ctx(O.cx[q], N.cx[q], c->sin, "call (may read)", fn, w, true, say, N.lf[q]); }
        else ok &= same_ctx(O.cx[q], N.cx[q], h_hook[w & 0xFFFF].in, "hook", fn, w, false, say, N.lf[q]);
        n_calls++; if (!ok) return false;
    }
    if (O.st == 1 && N.st == 1) {
        ok &= same_ctx(O.out, N.out, k.hrl, "return", fn, 0, false, say, N.in);
        const contract* last = O.who.empty() || O.who.back() >= 0xF0000000u ? nullptr : find(O.who.back() & 0x0FFFFFFFu, O.who.back() >> 28);
        for (int r = 0; r < 98; r++) if (r != 2) {
            uint64_t a, b, x, y; get(&O.in, r, &a, &b); get(&O.out, r, &x, &y);
            if (!in(k.mod, r) && !g_again && !(last && last->flags & 2 && in(last->mod, r)) && (a != x || b != y)) { printf("%08X: %s is not preserved by the old text (%llx -> %llx)\n", fn, rn(r), (unsigned long long)a, (unsigned long long)x); ok = false; }
            get(&N.in, r, &a, &b); get(&N.out, r, &x, &y);
            if (!in(k.cmod, r) && !in(k.mod, r) && !in(g_other, r) && (a != x || b != y)) { printf("%08X: ctx %s written by the new text, not in its list\n", fn, rn(r)); ok = false; }
        }
        std::vector<uint32_t> pgs; for (auto& p : O.mem) pgs.push_back(p.first); for (auto& p : N.mem) if (!O.mem.count(p.first)) pgs.push_back(p.first);
        g_seed = mix(seed);
        for (uint32_t pg : pgs) {
            const uint8_t *a = O.mem.count(pg) ? O.mem[pg].data() : nullptr, *b = N.mem.count(pg) ? N.mem[pg].data() : nullptr; uint8_t f[4096];
            first(pg, f);
            if (!a) a = f; if (!b) b = f;
            if (!memcmp(a, b, 4096)) continue;
            for (int q = 0; q < 4096; q++) if (a[q] != b[q] && !D.count((pg << 12) + q)) {
                { uint32_t x, y; memcpy(&x, a + (q & ~3), 4); memcpy(&y, b + (q & ~3), 4); if (eq32(__builtin_bswap32(x), __builtin_bswap32(y))) { q |= 3; continue; } }
                { uint64_t x, y; memcpy(&x, a + (q & ~7), 8); memcpy(&y, b + (q & ~7), 8); if (eq64(__builtin_bswap64(x), __builtin_bswap64(y))) { q |= 7; continue; } }
                uint64_t u; memcpy(&u, a + (q & ~7), 8); if (isjunk(__builtin_bswap64(u)) || isjunk(u)) { q |= 7; n_junkarg++; continue; }
                memcpy(&u, a + (q & ~15), 8); if (isjunk(u)) { q |= 15; continue; }
                if (g_tree && ((pg << 12) + q) - 0x0C800000u < g_top - 0x0C800000u) continue;              /* frames that are gone */
                if (g_tree) { memcpy(&u, b + (q & ~7), 8); if (isjunk(__builtin_bswap64(u)) || isjunk(u)) { q |= 7; continue; } memcpy(&u, b + (q & ~15), 8); if (isjunk(u)) { q |= 15; continue; } }
                printf("%08X: memory at %08x\n", fn, (pg << 12) + q); ok = false; break; }
            if (!ok) break;
        }
        if (ok) n_ok++;
    } else if (cut) n_cut++; else n_ok++;
    return ok;
}
#undef printf
static void load_elf(const char* path)
{
    FILE* f = fopen(path, "rb"); if (!f) { perror(path); exit(2); } std::vector<uint8_t> d; fseek(f, 0, SEEK_END); d.resize(ftell(f)); rewind(f); if (fread(d.data(), 1, d.size(), f) != d.size()) exit(2); fclose(f);
    auto be = [&](size_t o, int n) { uint64_t v = 0; for (int i = 0; i < n; i++) v = v << 8 | d[o + i]; return v; };
    uint64_t ph = be(0x20, 8); int n = (int)be(0x38, 2), sz = (int)be(0x36, 2); std::unordered_set<uint32_t> code, od;
    for (uint32_t i = 0; i < h_fn_count; i++) if (h_fn[i].kind == 0 && h_fn[i].flags & 1) code.insert(h_fn[i].addr);
    std::vector<uint32_t> words;
    for (int i = 0; i < n; i++) { size_t o = ph + i * sz; if (be(o, 4) != 1) continue; uint64_t fo = be(o + 8, 8), va = be(o + 16, 8), fs = be(o + 32, 8);
        for (uint64_t q = 0; q < fs; q++) { uint32_t a = (uint32_t)(va + q); auto& pg = g_image[a >> 12]; if (pg.empty()) pg.resize(4096); pg[a & 4095] = d[fo + q]; }
        for (uint64_t q = 0; q + 8 <= fs; q += 4) if (be(fo + q + 4, 4) == 0x0081EF60u && code.count((uint32_t)be(fo + q, 4))) { od.insert((uint32_t)(va + q)); g_opd.push_back((uint32_t)(va + q)); } }
    for (int i = 0; i < n; i++) { size_t o = ph + i * sz; if (be(o, 4) != 1) continue; uint64_t fo = be(o + 8, 8), va = be(o + 16, 8), fs = be(o + 32, 8);
        for (uint64_t q = 0; q + 4 <= fs; q += 4) if (od.count((uint32_t)be(fo + q, 4))) g_vt.push_back((uint32_t)(va + q)); }
    printf("%zu pages of the image, %zu descriptors, %zu words that point at one\n", g_image.size(), g_opd.size(), g_vt.size()); if (g_vt.empty()) exit(2);
}
/* instructions executed and time, on the plain store path, trials that ran to their end only */
static volatile uint64_t g_steps; static uint64_t g_steplimit = 400000;
static uintptr_t g_code_lo, g_code_hi, g_own_hi; static uint32_t* g_prof;     /* the lifted functions: the stand-ins and libc are not counted */
static void on_trap(int, siginfo_t*, void* u) { static uint64_t all; const uintptr_t pc = (uintptr_t)((ucontext_t*)u)->uc_mcontext.gregs[REG_RIP]; if (!g_steps) all = 0; if (pc >= g_code_lo && pc < g_code_hi && (pc < (uintptr_t)h_first || pc >= g_own_hi)) { g_steps++; if (g_prof) g_prof[(pc - g_code_lo) >> 4]++; }
    if (++all > g_steplimit) { ((ucontext_t*)u)->uc_mcontext.gregs[REG_EFL] &= ~0x100ll; if (g_in) { g_in = 0; siglongjmp(g_jb, 3); } } }
static unsigned char* g_flat;
static uint64_t steps(const contract& k, uint64_t seed, int nw, double* ns)
{
    struct sigaction sa = {}; sa.sa_sigaction = on_trap; sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER; sigaction(SIGTRAP, &sa, nullptr);
    const unsigned char* was = g_ppu_stk_map; g_ppu_stk_map = g_flat; g_wtrace_span = 0; *ns = 1e18; g_count = 1; g_steps = 0; run(k, seed, nw); uint64_t r = g_t[nw].st == 1 ? g_steps : 0; g_count = 2;
    for (int i = 0; r && i < 15; i++) { run(k, seed, nw); if (i) *ns = std::min(*ns, g_ns); }
    g_count = 0; g_ppu_stk_map = was; g_wtrace_span = 0xFFFFFFFFu; return r;
}
int main(int argc, char** argv)
{
    int trials = 8; uint32_t only = 0, sh = 0, ns = 1; int ot = -1; int kind = -1; long secs = 0; bool count = false; const char* prof = nullptr; std::unordered_set<uint32_t> list;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--trials")) trials = atoi(argv[++i]); else if (!strcmp(argv[i], "--only")) sscanf(argv[++i], "%x:%d", &only, &ot);
        else if (!strcmp(argv[i], "--dump")) g_dump = true; else if (!strcmp(argv[i], "--shard")) sscanf(argv[++i], "%u/%u", &sh, &ns);
        else if (!strcmp(argv[i], "--seconds")) secs = atol(argv[++i]);
        else if (!strcmp(argv[i], "--kind")) kind = !strcmp(argv[++i], "ppn");
        else if (!strcmp(argv[i], "--tree")) { g_tree = true; g_budget = 5900; } else if (!strcmp(argv[i], "--ppn")) memset(g_ppn_on, 1, 49); else if (!strcmp(argv[i], "--elf")) load_elf(argv[++i]); else if (!strcmp(argv[i], "--count")) count = true; else if (!strcmp(argv[i], "--profile")) prof = argv[++i];
        else if (!strcmp(argv[i], "--strict")) g_strict = true;
        else if (!strcmp(argv[i], "--watch")) g_watch = true;     /* (--strict) and who touches the save slot that is read */
        else if (!strcmp(argv[i], "--keep")) g_keep = true;        /* report where the last of the old runs parts, not the first */
        else if (!strcmp(argv[i], "--list")) { FILE* f = fopen(argv[++i], "r"); unsigned a; while (f && fscanf(f, "%x", &a) == 1) list.insert(a); if (f) fclose(f); }
    }
    vm_base = (uint8_t*)mmap(nullptr, VM_SIZE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); g_map = (uint8_t*)calloc(VM_SIZE >> 12, 1);
    unsigned char* stk = (unsigned char*)malloc((1u << 22) + 16); memset(stk, 0xFF, (1u << 22) + 16); g_ppu_stk_map = stk;
    vm_inl_span = 0; vm_st_span = 0; g_wtrace_lo = 0; g_wtrace_span = 0xFFFFFFFFu;      /* every access out of line, where it is recorded */
    static char alt[1 << 16]; stack_t ss = {}; ss.ss_sp = alt; ss.ss_size = sizeof alt; sigaltstack(&ss, nullptr);
    struct sigaction sa = {}; sa.sa_sigaction = on_signal; sa.sa_flags = SA_SIGINFO | SA_NODEFER | SA_ONSTACK; sigaction(SIGALRM, &sa, nullptr);
    sigemptyset(&sa.sa_mask); sigaddset(&sa.sa_mask, SIGALRM); for (int s : {SIGSEGV, SIGBUS, SIGFPE, SIGILL}) sigaction(s, &sa, nullptr);
    g_flat = (unsigned char*)calloc((1u << 22) + 16, 1); uint64_t so = 0, sn = 0; double to = 0, tn = 0;
    g_code_lo = ~(uintptr_t)0; for (uint32_t i = 0; i < h_fn_count; i++) for (uintptr_t p : {(uintptr_t)h_fn[i].o, (uintptr_t)h_fn[i].n}) if (p) g_code_lo = std::min(g_code_lo, p), g_code_hi = std::max(g_code_hi, p + 0x10000);
    g_own_hi = g_code_hi; for (uint32_t i = 0; i < h_fn_count; i++) for (uintptr_t p : {(uintptr_t)h_fn[i].o, (uintptr_t)h_fn[i].n}) if (p > (uintptr_t)on_trap) g_own_hi = std::min(g_own_hi, p);      /* (this file may lie between them) */
    if (prof) g_prof = (uint32_t*)calloc(((g_code_hi - g_code_lo) >> 4) + 1, 4);      /* counted instructions by address / 16 */
    uint32_t fns = 0, bad = 0; const time_t t0 = time(nullptr); bool late = false;
    for (uint32_t i = 0; i < h_fn_count; i++) {
        const contract& k = h_fn[i]; if ((only && k.addr != only) || (ns > 1 && i % ns != sh) || (kind >= 0 && (int)k.kind != kind) || (!list.empty() && !list.count(k.addr)) || !k.o || !k.n) continue;
        if (secs && time(nullptr) - t0 >= secs) { late = true; break; }
        fns++; bool ok = true;
        for (int t = 0; t < trials && ok; t++) { if (ot >= 0 && t != ot) continue; ok = check(k, mix(k.addr ^ (uint64_t)k.kind << 32) ^ t); if (!ok) { printf("  FAILED %s_%08X trial %d\n", k.kind ? "ppn" : "func", k.addr, t); n_bad++; }
            if (ok && count && g_t[0].st == 1 && g_t[1].st == 1) { double a, b; uint64_t x = steps(k, mix(k.addr ^ (uint64_t)k.kind << 32) ^ t, 0, &a), y = x ? steps(k, mix(k.addr ^ (uint64_t)k.kind << 32) ^ t, 1, &b) : 0;
                if (x && y) { so += x; sn += y; to += a; tn += b; printf("  count %s_%08X trial %d: %llu -> %llu instructions, %.0f -> %.0f ticks, %zu stand-ins\n", k.kind ? "ppn" : "func", k.addr, t, (unsigned long long)x, (unsigned long long)y, a, b, g_t[0].cx.size()); } } }
        if (!ok) bad++;
    }
    if (late) printf("stopped by the time limit\n");
    if (FILE* f = prof ? fopen(prof, "w") : nullptr) { for (uintptr_t q = 0; q <= (g_code_hi - g_code_lo) >> 4; q++) if (g_prof[q]) fprintf(f, "%zx %u\n", (size_t)(g_code_lo + (q << 4)), g_prof[q]); fclose(f); }
    printf("%u functions, %u bad; trials: %llu same, %llu same up to the event limit, %llu timed out, %llu bad; %llu calls compared, %llu save slots dropped, %llu leftovers seen by a reader in the old run, %llu may-be arguments not passed, %llu words both a NaN, %llu switches out of their table, %llu slow alignments\n",
        fns, bad, (unsigned long long)n_ok, (unsigned long long)n_cut, (unsigned long long)n_time, (unsigned long long)n_bad, (unsigned long long)n_calls, (unsigned long long)n_drop, (unsigned long long)n_junkarg, (unsigned long long)n_soft, (unsigned long long)n_nan, (unsigned long long)n_out, (unsigned long long)n_slow);
    printf("   %zu functions read a save slot in %llu trials:", g_slotfn.size(), (unsigned long long)n_slot); for (uint32_t a : g_slotfn) printf(" %08X", a); printf("\n");
    if (n_wild) printf("   %llu trials with the stack pointer on random data\n", (unsigned long long)n_wild);
    if (g_tree) printf("   %llu may-be arguments of them made equal\n", (unsigned long long)n_sync), printf("   %llu indirect calls went to a real function\n", (unsigned long long)n_real);
    if (count) printf("   counted: %llu -> %llu instructions, %.0f -> %.0f ticks\n", (unsigned long long)so, (unsigned long long)sn, to, tn);
    for (auto& p : g_soft) printf("   not passed: %s %llu\n", p.first.c_str(), (unsigned long long)p.second);
    return bad != 0;
}
