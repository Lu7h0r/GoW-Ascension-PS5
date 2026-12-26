/*
 * SPU_LL_SEQ (spu_coherency.c): reservations by version and the GETLLAR without a lock, tested through the real
 * channel paths (spu_channels.c compiled in) and the real PPU paths (ppu_memory.h).
 *
 *   test_ll_seq diff <ops> <seed>...    one thread, 4 contexts, random commands (GETLLAR, PUTLLC, PUTLLUC, PUTs,
 *                                       PPU stores, lwarx/stwcx., HLE writes, event mask / ack / count / read):
 *                                       SPU_LL_SEQ on against off, every result, memory, local store, the
 *                                       reservation and the pending event compared after every command
 *   test_ll_seq stress <seconds> <seed> [switch]   6 SPU + 2 PPU threads: no torn line, no lost update, no
 *                                       reservation that survives another's write; "switch": a ninth thread turns
 *                                       SPU_LL_SEQ and the lock's mode on and off meanwhile
 *   test_ll_seq event <rounds> <seed>   no lost event: one context reserves, another agent writes (7 kinds, the same
 *                                       bytes too), the first must see it (masked and unmasked)
 *   test_ll_seq dekker <rounds>         PUT my flag, GETLLAR the other's: never both old
 *   test_ll_seq bench <threads> <think ns> <seconds>   the render jobs' counters: one hot line, GETLLAR/PUTLLC +1
 *   test_ll_seq poll <pollers> <seconds>               read-only GETLLAR of one line that a PUTLLC changes at 100 kHz
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint8_t g_guest_mem[1u << 20] __attribute__((aligned(4096)));
uint8_t* vm_base = g_guest_mem;
uint32_t ppu_vm_size = 0;

#include "spu_channels.c"
#include "../ppu/ppu_memory.h"
#include "harness_stubs_ch.h"

uint32_t g_ww_lo = 0xFFFFFFFFu, g_ww_hi = 0;
int      g_resv_store_active = 0;
void ppu_resv_break_store(uint64_t ea) { (void)ea; }
void ps3_ww_report_inline(uint32_t addr, uint64_t val, int width) { (void)addr; (void)val; (void)width; }
extern unsigned char g_spu_coh_bitmap[];

#define LR 0x400u
#define LSA_LL 0x1000u
#define LSA_W  0x2000u

static uint32_t xs(uint32_t* s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return *s = x; }
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec; }
static void wrch(spu_context* c, uint32_t ch, uint32_t v) { spu_wrch(c, ch, spu_make_preferred_u32(v)); }
static void ll_cmd(spu_context* c, uint32_t lsa, uint32_t ea, uint32_t cmd)
{
    wrch(c, MFC_LSA, lsa); wrch(c, MFC_EAH, 0); wrch(c, MFC_EAL, ea); wrch(c, MFC_Cmd, cmd);
}
static void put_cmd(spu_context* c, uint32_t lsa, uint32_t ea, uint32_t size)
{
    wrch(c, MFC_LSA, lsa); wrch(c, MFC_EAH, 0); wrch(c, MFC_EAL, ea); wrch(c, MFC_Size, size);
    wrch(c, MFC_TagID, 1); wrch(c, MFC_Cmd, MFC_PUT_CMD);
}
static uint32_t ld32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
static void st32(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
static uint32_t atomic_stat(spu_context* c) { return spu_rdch(c, MFC_RdAtomicStat)._u32[0]; }
/* the version counter a line uses (spu_coherency.c, ll_ver_l7) */
static unsigned bucket(uint32_t ea) { const uint32_t h = (ea >> 7) * 2654435761u; return (h >> 26) * 14u + ((((h >> 10) & 0xFFFFu) * 14u) >> 16); }
static void hle_write(uint32_t ea, uint32_t v)
{
    spu_lockline_lock();
    st32(vm_base + ea, v);
    if (spu_coh_is_reserved(ea & ~127u)) spu_coh_notify_write(ea & ~127u);
    spu_lockline_unlock();
}

/* ------------------------------------------------------------------ diff */
#define DC 4
#define DL 8
static spu_context g_dc[DC];
static uint32_t g_dl[DL];
typedef struct { uint32_t r[4]; uint32_t mem, ls, st[DC]; uint8_t op, c, l; } rec;
static uint32_t crc(const uint8_t* p, size_t n) { uint64_t h = 1469598103934665603ull; for (size_t i = 0; i < n; i += 8) { uint64_t v; memcpy(&v, p + i, 8); h = (h ^ v) * 1099511628211ull; h ^= h >> 29; } return (uint32_t)(h ^ (h >> 32)); }
static void diff_run(uint32_t seed, unsigned ops, int seq, rec* out, unsigned long long* n_ok, unsigned long long* n_lr)
{
    uint32_t rng = seed * 2654435761u | 1u;
    for (int c = 0; c < DC; c++) { spu_coh_unregister(&g_dc[c]); spu_context_init(&g_dc[c], (uint32_t)c); }
    memset(g_guest_mem, 0, sizeof g_guest_mem);
    memset(g_spu_coh_bitmap, 0, (1u << 20) >> 10);
    g_spu_ll_seq = seq;
    ppu_context pc; memset(&pc, 0, sizeof pc);
    uint32_t lwv = 0, lwa = 0;
    for (unsigned i = 0; i < ops; i++) {
        rec* const o = &out[i];
        memset(o, 0, sizeof *o);
        const unsigned op = xs(&rng) % 20, ci = xs(&rng) % DC;
        unsigned li = xs(&rng) % DL;
        const uint32_t a = xs(&rng), b = xs(&rng), same = xs(&rng) % 3 == 0;
        spu_context* const c = &g_dc[ci];
        /* half of the time the line the context reserved last */
        if ((a & 0x100) && c->resv_ea) for (unsigned k = 0; k < DL; k++) if (g_dl[k] == c->resv_ea) li = k;
        const uint32_t ea = g_dl[li];
        o->op = (uint8_t)op; o->c = (uint8_t)ci; o->l = (uint8_t)li;
        switch (op) {
        case 0: case 1: case 2: case 3: ll_cmd(c, LSA_LL, ea, MFC_GETLLAR_CMD); o->r[0] = atomic_stat(c); break;
        case 4: case 5: case 6:
            if (!same) st32(c->ls + LSA_LL + (b & 124u), a);
            ll_cmd(c, LSA_LL, ea, MFC_PUTLLC_CMD); o->r[0] = atomic_stat(c); *n_ok += o->r[0] == 0; break;
        case 7: ll_cmd(c, LSA_LL, ea, MFC_PUTLLUC_CMD); o->r[0] = atomic_stat(c); break;
        case 8: case 9: {      /* a PUT, over up to 4 lines; "same": the bytes that are there */
            static const uint32_t sz[] = { 4, 16, 16, 128, 256, 384 };
            const uint32_t n = sz[a % 6], ad = (ea + (n == 4 ? (b & 124u) : (b & 112u))) & ~(n == 4 ? 3u : 15u);
            const uint32_t ls = LSA_W + (ad & 127u);
            if (same) memcpy(c->ls + ls, vm_base + ad, n);
            else for (uint32_t k = 0; k < n; k += 4) st32(c->ls + ls + k, a + k);
            put_cmd(c, ls, ad, n); break; }
        case 10: case 11: { const uint32_t ad = ea + (b & 124u); vm_write32(ad, same ? ld32(vm_base + ad) : a); break; }
        case 12: lwa = ea + (b & 124u); lwv = ppu_lwarx(&pc, lwa); o->r[0] = lwv; break;
        case 13: if (lwa) o->r[0] = (uint32_t)ppu_stwcx(&pc, lwa, same ? lwv : a); break;
        case 14: hle_write(ea + (b & 124u), same ? ld32(vm_base + ea + (b & 124u)) : a); break;
        case 15: { static const uint32_t m[] = { 0, 0, 2, LR, LR | 2u }; wrch(c, SPU_WrEventMask, m[a % 5]); break; }
        case 16: { static const uint32_t m[] = { LR, 0xFFFFFFFFu, 2 }; wrch(c, SPU_WrEventAck, m[a % 3]); break; }
        case 17: case 18:
            o->r[0] = spu_rchcnt(c, SPU_RdEventStat);
            if (o->r[0]) { o->r[1] = spu_rdch(c, SPU_RdEventStat)._u32[0]; *n_lr += (o->r[1] & LR) != 0; }
            break;
        case 19:   /* bring every context's reservation up to date: what a masked event and the reservation are now */
            for (int k = 0; k < DC; k++) {
                spu_coh_settle(&g_dc[k]);
                o->st[k] = (g_dc[k].resv_valid != 0 ? 1u : 0u) | (g_dc[k].event_status & ~0u) << 1;
            }
            break;
        }
        for (unsigned k = 0; k < DL; k++) o->mem = o->mem * 31u + crc(vm_base + g_dl[k], 128u * 4u);
        o->ls = crc(c->ls + LSA_LL, 128) * 31u + crc(c->resv_line, 128);
    }
}
static int cmd_diff(int argc, char** argv)
{
    const unsigned ops = (unsigned)atoi(argv[2]);
    rec* a = malloc(sizeof(rec) * ops); rec* b = malloc(sizeof(rec) * ops);
    unsigned long long total = 0, bad = 0, ok = 0, lr = 0, okb = 0, lrb = 0;
    for (unsigned k = 0; k < DL; k++) {   /* lines 0x800 apart, every line a PUT can reach on its own version */
        for (uint32_t ea = k ? g_dl[k - 1] + 0x800u : 0x40000u; ; ea += 0x80u) {
            int hit = 0;
            for (unsigned q = 0; q <= k && !hit; q++) for (uint32_t x = 0; x < 512u && !hit; x += 128u) for (uint32_t y = 0; y < 512u; y += 128u) {
                const uint32_t p = (q == k ? ea : g_dl[q]) + x, r = ea + y;
                if (p != r && bucket(p) == bucket(r)) { hit = 1; break; } }
            if (!hit) { g_dl[k] = ea; break; }
        }
    }
    for (int s = 3; s < argc; s++) {
        const uint32_t seed = (uint32_t)atoi(argv[s]);
        diff_run(seed, ops, 0, a, &ok, &lr);
        diff_run(seed, ops, 1, b, &okb, &lrb);
        for (unsigned i = 0; i < ops; i++) {
            total++;
            if (memcmp(&a[i], &b[i], sizeof(rec))) {
                if (bad++ < 5) fprintf(stderr, "seed %u op %u (kind %u ctx %u line %u): old r %X %X mem %08X ls %08X st %X %X %X %X | new r %X %X mem %08X ls %08X st %X %X %X %X\n",
                    seed, i, a[i].op, a[i].c, a[i].l, a[i].r[0], a[i].r[1], a[i].mem, a[i].ls, a[i].st[0], a[i].st[1], a[i].st[2], a[i].st[3],
                    b[i].r[0], b[i].r[1], b[i].mem, b[i].ls, b[i].st[0], b[i].st[1], b[i].st[2], b[i].st[3]);
                break;
            }
        }
    }
    printf("%s diff: %llu commands, %llu seeds with a difference; PUTLLCs committed %llu / %llu, lost events read %llu / %llu\n",
           bad ? "FAIL" : "PASS", total, bad, ok, okb, lr, lrb);
    return bad != 0;
}

/* ---------------------------------------------------------------- stress */
#define NS 6
#define NP 2
#define NC 8                          /* counter lines */
#define NU 6                          /* uniform lines: every word equal, whole-line writers only */
static spu_context g_c[NS];
static uint32_t g_cl[NC], g_ul[NU];
#define GROUP 0x000A0000u             /* 256-byte PUTs over G+64..G+319 */
static volatile int g_go, g_stop;
static uint32_t g_seed;
static unsigned long long g_inc[NS][NC], g_pinc[NP][NC], g_torn[NS], g_stale[NS], g_getl[NS], g_fail[NS], g_ops[NS], g_own[NS];
static uint32_t g_lput[NS][NC], g_lpst[NP][NC];

static void sinc(spu_context* c, int t, uint32_t line, unsigned w, unsigned long long* n)
{
    for (;;) {
        ll_cmd(c, LSA_LL, line, MFC_GETLLAR_CMD); g_getl[t]++;
        st32(c->ls + LSA_LL + 4 * w, ld32(c->ls + LSA_LL + 4 * w) + 1);
        ll_cmd(c, LSA_LL, line, MFC_PUTLLC_CMD);
        if (c->atomic_stat == 0) { ++*n; return; }
        g_fail[t]++;
    }
}
static int uniform(const uint8_t* p) { const uint32_t v = ld32(p); for (int k = 1; k < 32; k++) if (ld32(p + 4 * k) != v) return 0; return 1; }
static void* st_spu(void* p)
{
    const int t = (int)(intptr_t)p;
    spu_context* c = &g_c[t];
    uint32_t rng = (g_seed + 1u) * 2654435761u ^ (0x9E3779B9u * (uint32_t)(t + 1)), seq = 0;
    if (!rng) rng = 1;
    while (!g_go) {}
    while (!g_stop) {
        const uint32_t r = xs(&rng);
        g_ops[t]++;
        switch (r % 12) {
        default: sinc(c, t, g_cl[(r >> 8) % NC], 0, &g_inc[t][(r >> 8) % NC]); break;
        case 6: {   /* a 4-byte PUT of its own word */
            const unsigned k = (r >> 8) % NC;
            st32(c->ls + LSA_W + 4 * (unsigned)t, ++seq);
            put_cmd(c, LSA_W + 4 * (unsigned)t, g_cl[k] + 64 + 4 * (unsigned)t, 4); g_lput[t][k] = seq; break; }
        case 7: {   /* its own PUT between GETLLAR and PUTLLC: the compare must still catch it, the reservation stays */
            const unsigned k = (r >> 8) % NC;
            ll_cmd(c, LSA_LL, g_cl[k], MFC_GETLLAR_CMD); g_getl[t]++;
            st32(c->ls + LSA_W + 4 * (unsigned)t, ++seq);
            put_cmd(c, LSA_W + 4 * (unsigned)t, g_cl[k] + 64 + 4 * (unsigned)t, 4); g_lput[t][k] = seq;
            st32(c->ls + LSA_LL, ld32(c->ls + LSA_LL) + 1);
            ll_cmd(c, LSA_LL, g_cl[k], MFC_PUTLLC_CMD);
            if (c->atomic_stat == 0) g_own[t]++;   /* committed a line without its own PUT: wrong */
            break; }
        case 8: case 9: {   /* uniform line: read it (whole?), write it back + 1 as a whole */
            const uint32_t l = g_ul[(r >> 8) % NU];
            ll_cmd(c, LSA_LL, l, MFC_GETLLAR_CMD); g_getl[t]++;
            if (!uniform(c->ls + LSA_LL)) g_torn[t]++;
            if (r & 0x10000) {
                const uint32_t v = r ^ (uint32_t)t;
                for (int k = 0; k < 32; k++) st32(c->ls + LSA_LL + 4 * k, v);
                if (r & 0x20000) ll_cmd(c, LSA_LL, l, MFC_PUTLLC_CMD);
                else if (r & 0x40000) ll_cmd(c, LSA_LL, l, MFC_PUTLLUC_CMD);
                else put_cmd(c, LSA_LL, l, 128);
            }
            break; }
        case 10:   /* the group: a counter beside a 256-byte PUT over three lines */
            if (t == 0) { for (int k = 0; k < 64; k++) st32(c->ls + LSA_W + 0x100 + 4 * k, r); put_cmd(c, LSA_W + 0x100, GROUP + 64, 256); }
            else {
                ll_cmd(c, LSA_LL, GROUP + 128, MFC_GETLLAR_CMD); g_getl[t]++;
                if (!uniform(c->ls + LSA_LL)) g_torn[t]++;
            }
            break;
        case 11: {   /* a stale reservation must not commit: reserve, let the line change (seen by a plain read), PUTLLC */
            const uint32_t l = g_ul[(r >> 8) % NU];
            ll_cmd(c, LSA_LL, l, MFC_GETLLAR_CMD); g_getl[t]++;
            const uint32_t v = ld32(c->ls + LSA_LL);
            int moved = 0;
            for (int k = 0; k < 200 && !moved; k++) { moved = ld32((const uint8_t*)vm_base + l) != v; __asm__ volatile("" ::: "memory"); }
            ll_cmd(c, LSA_LL, l, MFC_PUTLLC_CMD);
            if (moved && c->atomic_stat == 0) g_stale[t]++;
            break; }
        }
    }
    return NULL;
}
static void* st_ppu(void* p)
{
    const int pi = (int)(intptr_t)p;
    ppu_context* pc = (ppu_context*)calloc(1, sizeof(ppu_context));
    uint32_t rng = (0x85EBCA77u * (uint32_t)(pi + 7)) ^ g_seed, seq = 0;
    while (!g_go) {}
    while (!g_stop) {
        const uint32_t r = xs(&rng); const unsigned k = (r >> 8) % NC;
        if (r & 1) {
            for (;;) { const uint32_t v = ppu_lwarx(pc, g_cl[k] + 4); if (ppu_stwcx(pc, g_cl[k] + 4, v + 1)) break; }
            g_pinc[pi][k]++;
        } else if (r & 2) { vm_write32(g_cl[k] + 96 + 4 * (uint32_t)pi, ++seq); g_lpst[pi][k] = seq; }
        else if (r & 4) {   /* the HLE libraries' way: the whole lock, a whole line, sometimes with no notify at all */
            const uint32_t l = g_ul[(r >> 8) % NU];
            spu_lockline_lock();
            for (int q = 0; q < 32; q++) st32(vm_base + l + 4 * q, r);
            if (r & 0x10000000u) spu_coh_notify_write(l);
            spu_lockline_unlock();
        }
    }
    free(pc);
    return NULL;
}
static void* st_switch(void* p)
{
    uint32_t rng = 0x1234567u ^ g_seed; (void)p;
    while (!g_stop) {
        const uint32_t r = xs(&rng);
        if (r & 1) g_spu_ll_seq = (r >> 4) & 1; else spu_ll_set_mode((r >> 4) & 1);
        if (r & 0x3000000) { for (volatile unsigned d = (r >> 8) & 0x3FF; d; d--) {} }
        else { const struct timespec ts = { 0, (long)(r >> 8) % 200000 }; nanosleep(&ts, NULL); }
    }
    return NULL;
}
static int cmd_stress(int argc, char** argv)
{
    const double secs = atof(argv[2]); g_seed = (uint32_t)atoi(argv[3]);
    const int sw = argc > 4 && !strcmp(argv[4], "switch");
    int bad = 0; unsigned long long ops = 0, torn = 0, stale = 0, fails = 0, own = 0, incs = 0;
    /* the first four counter lines share one stripe and two of them one version; the rest are spread */
    { unsigned n = 0; uint32_t ea = 0x40000u; const unsigned b0 = bucket(ea); g_cl[n++] = ea;
      for (ea += 128; n < 2; ea += 128) if (bucket(ea) == b0) g_cl[n++] = ea;
      for (; n < 4; ea += 128) if (bucket(ea) / 14 == b0 / 14 && bucket(ea) != b0) g_cl[n++] = ea;
      for (uint32_t e2 = 0x90000u; n < NC; e2 += 0x480) g_cl[n++] = e2; }
    for (unsigned k = 0; k < NU; k++) g_ul[k] = 0xB0000u + k * 0x380u;
    for (int t = 0; t < NS; t++) { spu_context_init(&g_c[t], (uint32_t)t); }
    wrch(&g_c[5], SPU_WrEventMask, LR);   /* one context with the event enabled: it reserves by push */
    for (unsigned k = 0; k < NC; k++) ll_cmd(&g_c[0], LSA_LL, g_cl[k], MFC_GETLLAR_CMD);
    for (unsigned k = 0; k < NU; k++) ll_cmd(&g_c[0], LSA_LL, g_ul[k], MFC_GETLLAR_CMD);
    for (unsigned k = 0; k < 3; k++) ll_cmd(&g_c[0], LSA_LL, GROUP + 128 * k, MFC_GETLLAR_CMD);
    pthread_t th[NS + NP + 1];
    for (int t = 0; t < NS; t++) pthread_create(&th[t], NULL, st_spu, (void*)(intptr_t)t);
    for (int p = 0; p < NP; p++) pthread_create(&th[NS + p], NULL, st_ppu, (void*)(intptr_t)p);
    if (sw) pthread_create(&th[NS + NP], NULL, st_switch, NULL);
    g_go = 1;
    { const double t1 = now_s() + secs; while (now_s() < t1) { const struct timespec ts = { 0, 5000000 }; nanosleep(&ts, NULL); } }
    g_stop = 1;
    for (int i = 0; i < NS + NP + sw; i++) pthread_join(th[i], NULL);
    for (unsigned k = 0; k < NC; k++) {
        unsigned long long s = 0, ps = 0;
        for (int t = 0; t < NS; t++) s += g_inc[t][k];
        for (int p = 0; p < NP; p++) ps += g_pinc[p][k];
        incs += s + ps;
        if (ld32(vm_base + g_cl[k]) != (uint32_t)s) { fprintf(stderr, "line %u: SPU counter %u, committed %llu\n", k, ld32(vm_base + g_cl[k]), s); bad++; }
        if (ld32(vm_base + g_cl[k] + 4) != (uint32_t)ps) { fprintf(stderr, "line %u: PPU counter %u, committed %llu\n", k, ld32(vm_base + g_cl[k] + 4), ps); bad++; }
        for (int t = 0; t < NS; t++) if (ld32(vm_base + g_cl[k] + 64 + 4 * (uint32_t)t) != g_lput[t][k]) { fprintf(stderr, "line %u: SPU %d's PUT lost\n", k, t); bad++; }
        for (int p = 0; p < NP; p++) if (ld32(vm_base + g_cl[k] + 96 + 4 * (uint32_t)p) != g_lpst[p][k]) { fprintf(stderr, "line %u: PPU %d's store lost\n", k, p); bad++; }
    }
    for (int t = 0; t < NS; t++) { ops += g_ops[t]; torn += g_torn[t]; stale += g_stale[t]; fails += g_fail[t]; own += g_own[t]; }
    printf("%s stress%s seed %u: %.2f M SPU ops, %llu increments, torn lines %llu, stale commits %llu, commits over the own PUT %llu, lost updates %d; PUTLLC retries %llu\n",
           bad || torn || stale || own ? "FAIL" : "PASS", sw ? " (switching)" : "", g_seed, (double)ops / 1e6, incs, torn, stale, own, bad, fails);
    return bad || torn || stale || own;
}

/* ----------------------------------------------------------------- event */
static volatile uint32_t g_turn;      /* 2r: the writer waits; 2r + 1: the reservation stands, write */
static volatile uint32_t g_kind, g_evea;
static unsigned g_rounds;
static void* ev_writer(void* p)
{
    static spu_context w; spu_context_init(&w, 9); (void)p;
    ppu_context* pc = (ppu_context*)calloc(1, sizeof(ppu_context));
    for (uint32_t r = 0; r < g_rounds; r++) {
        while (__atomic_load_n(&g_turn, __ATOMIC_ACQUIRE) != 2 * r + 1) __builtin_ia32_pause();
        const uint32_t ea = g_evea, k = g_kind, same = k >> 4;
        switch (k & 15) {
        case 0: ll_cmd(&w, LSA_LL, ea, MFC_GETLLAR_CMD); if (!same) st32(w.ls + LSA_LL + 8, r); ll_cmd(&w, LSA_LL, ea, MFC_PUTLLC_CMD);
                if (w.atomic_stat) { fprintf(stderr, "event: the writer's PUTLLC failed\n"); exit(2); } break;
        case 1: memcpy(w.ls + LSA_LL, vm_base + ea, 128); if (!same) st32(w.ls + LSA_LL + 8, r); ll_cmd(&w, LSA_LL, ea, MFC_PUTLLUC_CMD); break;
        case 2: st32(w.ls + LSA_W + 4, same ? ld32(vm_base + ea + 4) : r); put_cmd(&w, LSA_W + 4, ea + 4, 4); break;
        case 3: memcpy(w.ls + LSA_W, vm_base + ea - 64, 256); if (!same) st32(w.ls + LSA_W + 64, r); put_cmd(&w, LSA_W + 64 - 64, ea - 64, 256); break;
        case 4: vm_write32(ea + 12, same ? ld32(vm_base + ea + 12) : r); break;
        case 5: for (;;) { const uint32_t v = ppu_lwarx(pc, ea + 16); if (ppu_stwcx(pc, ea + 16, same ? v : r)) break; } break;
        case 6: hle_write(ea + 20, same ? ld32(vm_base + ea + 20) : r); break;
        }
        __atomic_store_n(&g_turn, 2 * r + 2, __ATOMIC_RELEASE);
    }
    free(pc);
    return NULL;
}
static int cmd_event(int argc, char** argv)
{
    g_rounds = (unsigned)atoi(argv[2]); uint32_t rng = ((uint32_t)atoi(argv[3]) + 1u) * 2654435761u | 1u; (void)argc;
    static spu_context c; spu_context_init(&c, 1);
    pthread_t th; pthread_create(&th, NULL, ev_writer, NULL);
    unsigned long long lost = 0, com = 0, early = 0, own = 0;
    for (uint32_t r = 0; r < g_rounds; r++) {
        const uint32_t x = xs(&rng), ea = 0x40000u + ((x >> 8) & 31u) * 0x500u;
        const int unmasked = x & 1, late = (x >> 1) & 1, commit = (x >> 2) & 1, ownput = (x >> 3) & 1;
        wrch(&c, SPU_WrEventMask, unmasked && !late ? LR : 0);
        ll_cmd(&c, LSA_LL, ea, MFC_GETLLAR_CMD);
        wrch(&c, SPU_WrEventAck, LR);                       /* a clean slate; the reservation just made stays */
        if (ownput) { memcpy(c.ls + LSA_W, vm_base + ea, 16); put_cmd(&c, LSA_W, ea, 16); own++; }   /* same bytes: must cost nothing */
        if (unmasked && late) wrch(&c, SPU_WrEventMask, LR);   /* enabled with the reservation held */
        if (unmasked && spu_rchcnt(&c, SPU_RdEventStat)) early++;
        g_evea = ea; g_kind = (x >> 12) % 7 | ((x >> 20) & 1) << 4;
        __atomic_store_n(&g_turn, 2 * r + 1, __ATOMIC_RELEASE);
        while (__atomic_load_n(&g_turn, __ATOMIC_ACQUIRE) != 2 * r + 2) __builtin_ia32_pause();
        if (commit) { ll_cmd(&c, LSA_LL, ea, MFC_PUTLLC_CMD); if (c.atomic_stat == 0) com++; }
        if (!unmasked) wrch(&c, SPU_WrEventMask, LR);          /* only now: the pending bit must have been kept */
        if (!spu_rchcnt(&c, SPU_RdEventStat) || !(spu_rdch(&c, SPU_RdEventStat)._u32[0] & LR)) {
            if (lost++ < 5) fprintf(stderr, "round %u: no event (kind %X, unmasked %d late %d commit %d own %d)\n", r, g_kind, unmasked, late, commit, ownput); }
        wrch(&c, SPU_WrEventAck, LR);
        if (spu_rchcnt(&c, SPU_RdEventStat)) early++;
    }
    pthread_join(th, NULL);
    printf("%s event: %u rounds, lost events %llu, events nobody caused %llu, PUTLLCs that committed on a lost reservation %llu (own PUTs before: %llu)\n",
           lost || com || early ? "FAIL" : "PASS", g_rounds, lost, early, com, own);
    return lost || com || early;
}

/* ---------------------------------------------------------------- dekker */
static struct { volatile uint32_t v; char pad[124]; } g_dk_at[2]; static volatile uint32_t g_dk_seen[2];
static void dk_meet(int t, uint32_t step)
{
    __atomic_store_n(&g_dk_at[t].v, step, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&g_dk_at[1 - t].v, __ATOMIC_ACQUIRE) < step) {}
}
static void* dk_thread(void* p)
{
    const int t = (int)(intptr_t)p; spu_context* c = &g_c[t];
    const uint32_t mine = 0x40000u + 0x1000u * (uint32_t)t, other = 0x40000u + 0x1000u * (uint32_t)(1 - t);
    for (uint32_t r = 1; r <= g_rounds; r++) {
        st32(c->ls + LSA_W, r);
        dk_meet(t, 3 * r);
        for (volatile unsigned d = (r * 7u + (unsigned)t * 3u) % 13u; d; d--) {}
        put_cmd(c, LSA_W, mine, 4);
        ll_cmd(c, LSA_LL, other, MFC_GETLLAR_CMD);
        g_dk_seen[t] = ld32(c->ls + LSA_LL);
        dk_meet(t, 3 * r + 1);
        if (t == 0) { if (g_dk_seen[0] < r && g_dk_seen[1] < r) g_torn[0]++; if (g_dk_seen[0] >= r && g_dk_seen[1] >= r) g_stale[0]++; }
        dk_meet(t, 3 * r + 2);
    }
    return NULL;
}
static int cmd_dekker(char** argv)
{
    g_rounds = (unsigned)atoi(argv[2]);
    for (int t = 0; t < 2; t++) spu_context_init(&g_c[t], (uint32_t)t);
    if (argv[3]) for (int t = 0; t < 2; t++) ll_cmd(&g_c[t], LSA_LL, 0x40000u + 0x1000u * (uint32_t)t, MFC_GETLLAR_CMD);   /* marked first */
    else { ll_cmd(&g_c[0], LSA_LL, 0x41000u, MFC_GETLLAR_CMD); ll_cmd(&g_c[1], LSA_LL, 0x40000u, MFC_GETLLAR_CMD); }
    pthread_t th[2]; for (int t = 0; t < 2; t++) pthread_create(&th[t], NULL, dk_thread, (void*)(intptr_t)t);
    for (int t = 0; t < 2; t++) pthread_join(th[t], NULL);
    printf("%s dekker: %u rounds, both saw the old flag %llu times (both the new one %llu)\n", g_torn[0] ? "FAIL" : "PASS", g_rounds, g_torn[0], g_stale[0]);
    return g_torn[0] != 0;
}

/* ----------------------------------------------------------------- bench */
static unsigned g_think; static unsigned long long g_tick_ns1000;
static unsigned long long g_n[16], g_cyc[16];
static void* bn_thread(void* p)
{
    const int t = (int)(intptr_t)p; static spu_context cs[16]; spu_context* c = &cs[t]; spu_context_init(c, (uint32_t)t);
    cpu_set_t s; CPU_ZERO(&s); CPU_SET(2 * t, &s); sched_setaffinity(0, sizeof s, &s);
    uint32_t rng = 77u + (uint32_t)t * 991u;
    while (!g_go) {}
    while (!g_stop) {
        const uint64_t t0 = __builtin_ia32_rdtsc();
        for (;;) {
            ll_cmd(c, LSA_LL, 0x40000u, MFC_GETLLAR_CMD);
            st32(c->ls + LSA_LL + 4 * (unsigned)t, ld32(c->ls + LSA_LL + 4 * (unsigned)t) + 1);
            ll_cmd(c, LSA_LL, 0x40000u, MFC_PUTLLC_CMD);
            if (c->atomic_stat == 0) break;
        }
        const uint64_t t1 = __builtin_ia32_rdtsc();
        g_n[t]++; g_cyc[t] += t1 - t0;
        const uint64_t w = (uint64_t)(g_think / 2 + xs(&rng) % (g_think + 1)) * g_tick_ns1000 / 1000;
        while (__builtin_ia32_rdtsc() - t1 < w) {}
    }
    return NULL;
}
static void* pl_thread(void* p)
{
    const int t = (int)(intptr_t)p; static spu_context cs[16]; spu_context* c = &cs[t]; spu_context_init(c, (uint32_t)t);
    cpu_set_t s; CPU_ZERO(&s); CPU_SET(2 * t, &s); sched_setaffinity(0, sizeof s, &s);
    while (!g_go) {}
    while (!g_stop) {
        const uint64_t t0 = __builtin_ia32_rdtsc();
        ll_cmd(c, LSA_LL, 0x40000u, MFC_GETLLAR_CMD);
        if (t == 0) { st32(c->ls + LSA_LL, ld32(c->ls + LSA_LL) + 1); ll_cmd(c, LSA_LL, 0x40000u, MFC_PUTLLC_CMD); }
        const uint64_t t1 = __builtin_ia32_rdtsc();
        g_n[t]++; g_cyc[t] += t1 - t0;
        if (t == 0) while (__builtin_ia32_rdtsc() - t1 < 10 * g_tick_ns1000) {}   /* 10 us */
    }
    return NULL;
}
static void run_threads(void* (*f)(void*), int n, double secs)
{
    { const double a = now_s(); const uint64_t c0 = __builtin_ia32_rdtsc(); while (now_s() - a < 0.02) {} g_tick_ns1000 = (unsigned long long)((double)(__builtin_ia32_rdtsc() - c0) / ((now_s() - a) * 1e6)); }
    pthread_t th[16];
    for (int t = 0; t < n; t++) pthread_create(&th[t], NULL, f, (void*)(intptr_t)t);
    { const struct timespec ts = { 0, 20000000 }; nanosleep(&ts, NULL); }
    g_go = 1;
    { const double t1 = now_s() + secs; while (now_s() < t1) { const struct timespec ts = { 0, 5000000 }; nanosleep(&ts, NULL); } }
    g_stop = 1;
    for (int t = 0; t < n; t++) pthread_join(th[t], NULL);
}
int main(int argc, char** argv)
{
    if (argc < 3) return 2;
    if (g_spu_ll_seq < 0) spu_ll_seq_init();
    if (!strcmp(argv[1], "diff")) return cmd_diff(argc, argv);
    if (!strcmp(argv[1], "stress")) return cmd_stress(argc, argv);
    if (!strcmp(argv[1], "event")) return cmd_event(argc, argv);
    if (!strcmp(argv[1], "dekker")) return cmd_dekker(argv);
    if (!strcmp(argv[1], "bench")) {
        const int n = atoi(argv[2]); g_think = (unsigned)atoi(argv[3]);
        run_threads(bn_thread, n, atof(argv[4]));
        unsigned long long k = 0, cy = 0; for (int t = 0; t < n; t++) { k += g_n[t]; cy += g_cyc[t]; }
        printf("bench seq=%d: %d threads, think %u ns: %llu transactions, %.0f ns each (its thread's time)\n", g_spu_ll_seq, n, g_think, k, 1000.0 * (double)cy / (double)k / (double)g_tick_ns1000);
        return 0;
    }
    if (!strcmp(argv[1], "poll")) {
        const int n = 1 + atoi(argv[2]);
        run_threads(pl_thread, n, atof(argv[3]));
        unsigned long long k = 0, cy = 0; for (int t = 1; t < n; t++) { k += g_n[t]; cy += g_cyc[t]; }
        printf("poll seq=%d: %d pollers, %.0f ns a GETLLAR; the writer's transaction %.0f ns\n", g_spu_ll_seq, n - 1, 1000.0 * (double)cy / (double)k / (double)g_tick_ns1000, 1000.0 * (double)g_cyc[0] / (double)g_n[0] / (double)g_tick_ns1000);
        return 0;
    }
    return 2;
}
