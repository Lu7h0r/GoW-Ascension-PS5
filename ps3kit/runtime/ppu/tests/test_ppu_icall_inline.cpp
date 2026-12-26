// PPU_ICALL_INLINE (ppu_icall_inline.h) against ps3_indirect_call: the same guest calls through call sites built with it
// and without it, both against the real ppu_loader.cpp.
//
//   1. Random call trees (64 guest functions with call sites of their own; calls, b<cond>lrl, pending tail calls, targets
//      that are not registered, two addresses a table slot, functions registered anew between calls): the order of the
//      functions, every register at each of them and the thread's g_active_ctx must be the same.
//   2. The lab's switch while it runs, and a second thread that registers functions meanwhile.
//   3. What a call costs (cycles, "bench").
//
// Built by tools/test_ppu_icall_inline.py. Usage: test [calls [seeds]] | test bench
#include "ppu_recomp.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <atomic>
#include <thread>
#include <vector>
#include <x86intrin.h>
#include <sys/mman.h>
#include "win32_compat.h"

extern "C" {
uint8_t* vm_base;
uint32_t ppu_hle_inject_base = 0x20000000;
int spu_coh_is_reserved(uint32_t) { return 0; }
void spu_coh_notify_write(uint32_t) { std::abort(); }
void spu_lockline_lock(void) { std::abort(); }
void spu_lockline_unlock(void) { std::abort(); }
int spu_raw_reg_load(uint32_t, uint32_t*) { std::abort(); }
void spu_raw_reg_store(uint32_t, uint32_t, unsigned) { std::abort(); }
void cellGcm_ref_on_poll(void) { std::abort(); }
uint64_t ppu_thread_register_main(void) { return 1; }
void (*g_ppu_thread_entry_trampoline)(uint32_t, uint64_t, uint32_t, uint64_t);
const func_entry function_table[1] = {{0, nullptr, nullptr}};
const uint64_t function_table_count = 0;
uint32_t ps3_hle_count(void) { return 0; }
void ppu_register_function(uint64_t addr, void (*fn)(ppu_context*));
void ps3_indirect_call(ppu_context* ctx);
void ppu_icall_lab(const char* arg, char* out, unsigned long size);
extern PPU_THREAD_LOCAL ppu_context* g_active_ctx;
extern void (*const t_fns_a[64])(ppu_context*); extern void (*const t_fns_b[64])(ppu_context*);
void t_root_a(ppu_context*); void t_root_b(ppu_context*);
extern void (*const b_leaf_a[32])(ppu_context*); extern void (*const b_leaf_b[32])(ppu_context*);
void b_run_a(ppu_context*, int); void b_run_b(ppu_context*, int);
uint32_t b_tgt[4096];
}

struct script {
    uint64_t rng, hash, calls, left;
    int depth, bad_active;
    void (*const* fns)(ppu_context*);
    int rereg;
};
static thread_local script s;
static uint32_t rnd(void) { s.rng ^= s.rng << 13; s.rng ^= s.rng >> 7; s.rng ^= s.rng << 17; return (uint32_t)(s.rng >> 16); }
static void mix(uint64_t v) { s.hash = (s.hash ^ v) * 0x100000001B3ull; s.hash ^= s.hash >> 29; }

/* 96 addresses for the 64 functions: pairs 256 KB apart share a slot of the table; the last 16 are never registered. */
static uint32_t s_base = 0x00100000;
static uint32_t addr_of(uint32_t i) { return s_base + (i & 31) * 0x1C4 + (i >> 5) * 0x40000; }

extern "C" void t_seen(ppu_context* ctx, int id)
{
    s.calls++; s.depth++;
    mix((uint64_t)id); mix(ctx->ctr); mix(ctx->lr);
    for (int r = 0; r < 32; r++) mix(ctx->gpr[r]);
    if (g_active_ctx != ctx) s.bad_active++;
}
extern "C" uint32_t t_step(ppu_context* ctx, int id)
{
    const uint32_t r = rnd();
    if (!s.left || s.depth > 40 || (r & 7) < 3) { s.depth--; return 0; }
    s.left--;
    uint32_t t = rnd() % 88;
    if ((r >> 8) % 97 == 0) t = 88 + rnd() % 8;          /* nobody there */
    if (s.rereg && (r >> 16) % 61 == 0) {                 /* another function at an address that may be in the table */
        const uint32_t w = rnd() % 88;
        ppu_register_function(addr_of(w), s.fns[rnd() & 63]);
    }
    ctx->gpr[4] = rnd(); ctx->gpr[5] ^= id;
    switch ((r >> 4) & 15) {
    case 0: ctx->tramp_fn = (void (*)(void*))s.fns[rnd() & 63]; s.depth--; return 2;
    case 1: ctx->gpr[12] = addr_of(t); return 3;
    case 2: ctx->ctr = addr_of(t); return 4;
    default: ctx->ctr = addr_of(t); return 1;
    }
}

static void reg_all(void (*const* fns)(ppu_context*))
{ for (uint32_t i = 0; i < 88; i++) ppu_register_function(addr_of(i), fns[(i * 7) & 63]); }

struct result { uint64_t hash, calls; int bad; ppu_context ctx; };
static void run(int which, uint64_t seed, uint64_t calls, int rereg, result* out)
{
    static thread_local ppu_context ctx; memset(&ctx, 0, sizeof ctx);
    s = script(); s.rng = seed * 0x9E3779B97F4A7C15ull | 1; s.hash = 0xCBF29CE484222325ull; s.fns = which ? t_fns_a : t_fns_b; s.rereg = rereg;
    reg_all(s.fns);
    g_active_ctx = &ctx;   /* as ppu_thread_entry_trampoline does */
    ctx.gpr[1] = 0xD0000000; ctx.thread_id = 1;
    uint64_t done = 0;
    while (done < calls) {
        s.left = 400; s.depth = 0;
        ctx.ctr = addr_of(rnd() % 88); ctx.lr = 0;
        (which ? t_root_a : t_root_b)(&ctx);
        if (ctx.tramp_fn) { fprintf(stderr, "a tail call was left pending\n"); std::exit(1); }
        done = s.calls;
    }
    g_active_ctx = nullptr;
    out->hash = s.hash; out->calls = s.calls; out->bad = s.bad_active; out->ctx = ctx;
}

static double per_call(void (*f)(ppu_context*, int), int blocks, int warm, int reps)
{
    static ppu_context ctx; memset(&ctx, 0, sizeof ctx); g_active_ctx = &ctx;
    for (int i = 0; i < warm; i++) f(&ctx, blocks);
    double best = 1e18;
    for (int k = 0; k < 15; k++) {
        const uint64_t t0 = __rdtsc();
        for (int i = 0; i < reps; i++) f(&ctx, blocks);
        const double c = (double)(__rdtsc() - t0) / ((double)reps * blocks * 64);
        if (c < best) best = c;
    }
    return best;
}
static void bench(void)
{
    static const int nb[] = { 1, 4, 16, 32 };
    printf("  cycles a call (TSC), a function of 3 instructions behind it; sites in a row, targets among them\n");
    printf("  %-8s%-10s%-26s%-26s\n", "sites", "targets", "one jump (as built now)", "a jump a site");
    for (int t = 1; t <= 32; t = t == 1 ? 8 : t * 4)
        for (int b : nb) {
            double r[2];
            for (int which = 0; which < 2; which++) {
                void (*const* lf)(ppu_context*) = which ? b_leaf_a : b_leaf_b;
                for (int i = 0; i < 32; i++) ppu_register_function(0x200000 + i * 0x90, lf[i]);
                uint64_t x = 12345;
                for (int i = 0; i < 4096; i++) { x = x * 6364136223846793005ull + 1442695040888963407ull; b_tgt[i] = 0x200000 + (uint32_t)((x >> 33) % t) * 0x90; }
                r[which] = per_call(which ? b_run_a : b_run_b, b, 40, 20000 / (b * 64) + 1);
            }
            printf("  %-8d%-10d%-26.1f%-26.1f\n", b * 64, t, r[0], r[1]);
        }
}

int main(int argc, char** argv)
{
    vm_base = (uint8_t*)mmap(0, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (argc > 1 && !strcmp(argv[1], "bench")) { bench(); return 0; }
    const uint64_t calls = argc > 1 ? strtoull(argv[1], 0, 0) : 200000;
    const int seeds = argc > 2 ? atoi(argv[2]) : 8;
    uint64_t total = 0; int bad = 0; char line[200];
    for (int sd = 1; sd <= seeds; sd++)
        for (int rr = 0; rr < 2; rr++) {
            result a, b;
            run(0, sd, calls, rr, &b); run(1, sd, calls, rr, &a);
            total += a.calls;
            if (a.hash != b.hash || a.calls != b.calls || memcmp(a.ctx.gpr, b.ctx.gpr, sizeof a.ctx.gpr) || a.bad || b.bad) {
                printf("seed %d%s: DIFFERENT (calls %llu %llu, g_active_ctx wrong %d %d)\n", sd, rr ? " registering" : "",
                       (unsigned long long)b.calls, (unsigned long long)a.calls, b.bad, a.bad); bad++; }
        }
    printf("  %llu calls of %d seeds, with and without new registrations: %s\n", (unsigned long long)total, seeds, bad ? "DIFFERENT" : "the same order, registers and g_active_ctx");
    /* the table switched off and on, and other functions registered, while a second thread calls */
    {
        result ref; run(1, 99, calls, 0, &ref);
        std::atomic<int> stop{0}; unsigned long flips = 0; int wrong = 0;
        std::thread th([&] { while (!stop) { char o[200]; ppu_icall_lab(flips & 1 ? "1" : "0", o, sizeof o);
            for (int i = 0; i < 200; i++) ppu_register_function(0x00A00000 + (flips * 200 + i) % 60000 * 4, t_fns_a[i & 63]); flips++; } });
        for (int i = 0; i < 6; i++) { result r; run(1, 99, calls, 0, &r); if (r.hash != ref.hash || r.bad) wrong++; }
        stop = 1; th.join();
        printf("  6 runs beside a thread that switched the table %lu times and registered %lu functions: %s\n", flips, flips * 200, wrong ? "DIFFERENT" : "the same");
        bad += wrong;
    }
    ppu_icall_lab("1", line, sizeof line); printf("  %s", line);
    printf(bad ? "FAILED\n" : "ok\n");
    return bad ? 1 : 0;
}
