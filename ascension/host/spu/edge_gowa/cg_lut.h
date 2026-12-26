/* v00.97: the colour table job (jobmod_875ff4359459, workload 4): a finished table is used again.
 *
 * Every frame the game makes its colour grading table anew: 32 x 32 x 32 colours, in eight jobs of four slices, each a
 * call of 0x42F8 (the grading's matrices, then hue, saturation and value of every colour and back, the curves, the
 * gamma). Its settings hardly ever change: 2,000 calls saved in the town (6 s) had one set of settings, so eight
 * different calls, each made 250 times over. That was ~6.4% of the process's CPU samples, about half a core, and one of
 * the six SPUs for 10 ms of a 19 ms frame, often while the main thread waited for the other jobs.
 *
 * 0x42F8 uses no channel, and what it writes depends only on what is compared here (cg_key): its arguments, the
 * settings (0x100 bytes at r3), its constants (0x7A80..0x7B80) and its own tables with their "made" flag
 * (0x38AA0..0x38B20: C++ statics; found by the test, which changes everything else at random). It writes the slices at
 * r4, its tables (0x37E20..0x38B20) and its frame, and leaves the volatile registers.
 * CG/42F8 (its entry, "entrada"): a call whose results are kept has them put in place and returns; any other one runs
 * the lifted code from here, as a call of its own with the same link, and its results are kept.
 * r2-r79 are what the kept call left (the ABI makes them dead at the return); r80-r127 and r0 are the caller's, and
 * the frame's saved registers are written as the prologue does.
 * Every 1,024th call that could use a kept result runs the lifted code instead and the two are compared; one difference
 * and nothing kept is used any more ("[cg-lut] ... WRONG" in the log).
 * Off: GOWA_EDGE_OFF=CG, or live with the lab's "edge disable CG/42F8". Test: tests/run_cg_lut.sh. */
#ifndef GOWA_CG_LUT_H
#define GOWA_CG_LUT_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CG_N       32u          /* the table's side: the only one kept */
#define CG_SETS    32u          /* results kept: four settings of eight calls */
#define CG_OUT     0x10000u     /* four slices of 32 x 32 colours of 16 bytes */
#define CG_TAB     0x37E20u
#define CG_TAB_N   0xD00u       /* ..0x38B20 */
#define CG_STAT    0x38AA0u     /* the statics: a part of the key too */
#define CG_CONST   0x7A80u
#define CG_FRAME   0x160u
#define CG_LOCALS  0xE0u        /* the frame below the saved registers; some of it is written on some paths only */
#ifndef CG_CHECK_EVERY
#define CG_CHECK_EVERY 1024u
#endif

typedef struct cg_key {
    uint32_t r1, r3, r4, r5, r6, r7, pad[2];
    u128 r8;
    uint8_t set[0x100], cst[0x100], stat[0x80];
} cg_key;
typedef struct cg_ent {
    volatile int32_t state;     /* 0 empty, 1 being written, 2 ready */
    volatile int32_t readers;
    volatile uint32_t stamp;    /* the last use */
    uint32_t pad;
    uint64_t hash;
    cg_key key;
    u128 regs[80];              /* r2..r79 */
    uint32_t wrote;             /* the quadwords of locals[] the call changed */
    uint8_t tab[CG_TAB_N], locals[CG_LOCALS];
    uint8_t out[CG_OUT] __attribute__((aligned(64)));
} cg_ent;
typedef struct cg_call { const spu_context* inside; cg_key key; } cg_call;   /* inside: the lifted code is being run from here */

static cg_ent s_cg[CG_SETS] __attribute__((aligned(64)));
static volatile uint32_t s_cg_stamp;
static volatile int32_t s_cg_bad;
static volatile uint64_t s_cg_hit, s_cg_miss, s_cg_ok;
static SPU_THREAD_LOCAL cg_call t_cg;

void jobmod_875ff4359459_e3830_spu_func_000042F8(spu_context* ctx);

/* the call's key; 0: not a call of the known shape */
static int cg_make_key(const spu_context* ctx, cg_key* k)
{
    const uint8_t* const ls = ctx->ls;
    memset(k, 0, sizeof *k);
    k->r1 = ctx->gpr[1]._u32[0]; k->r3 = ctx->gpr[3]._u32[0]; k->r4 = ctx->gpr[4]._u32[0];
    k->r5 = ctx->gpr[5]._u32[0]; k->r6 = ctx->gpr[6]._u32[0]; k->r7 = ctx->gpr[7]._u32[0];
    k->r8 = ctx->gpr[8];
    if (k->r5 != CG_N || k->r7 != CG_OUT / (CG_N * CG_N * 16u) || ((k->r1 | k->r3 | k->r4) & 15u)) return 0;
    /* the settings after the constants, the slices after them, the tables, and the stack above them all */
    if (k->r3 < CG_CONST + 0x100u || k->r3 > CG_TAB || k->r4 < k->r3 + 0x100u || k->r4 > CG_TAB - CG_OUT) return 0;
    if (k->r1 < CG_TAB + CG_TAB_N + CG_FRAME + 0x200u || k->r1 > SPU_LS_SIZE - 0x20u) return 0;
    memcpy(k->set, ls + k->r3, sizeof k->set);
    memcpy(k->cst, ls + CG_CONST, sizeof k->cst);
    memcpy(k->stat, ls + CG_STAT, sizeof k->stat);
    return 1;
}
static uint64_t cg_hash(const cg_key* k)
{
    const uint8_t* p = (const uint8_t*)k; uint64_t h = 0x9E3779B97F4A7C15ull;
    for (size_t i = 0; i + 8 <= sizeof *k; i += 8) { uint64_t w; memcpy(&w, p + i, 8); h = (h ^ w) * 0xD6E8FEB86659FD93ull; h ^= h >> 32; }
    return h;
}
/* the entry with this key, held for reading (cg_release), or NULL */
static cg_ent* cg_find(const cg_key* k, uint64_t h)
{
    for (uint32_t i = 0; i < CG_SETS; i++) {
        cg_ent* const e = &s_cg[i];
        if (__atomic_load_n(&e->state, __ATOMIC_ACQUIRE) != 2 || e->hash != h) continue;
        __atomic_fetch_add(&e->readers, 1, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&e->state, __ATOMIC_SEQ_CST) == 2 && e->hash == h && !memcmp(&e->key, k, sizeof *k)) return e;
        __atomic_fetch_sub(&e->readers, 1, __ATOMIC_SEQ_CST);
    }
    return NULL;
}
static void cg_release(cg_ent* e) { __atomic_fetch_sub(&e->readers, 1, __ATOMIC_SEQ_CST); }

static __attribute__((noinline)) void cg_say(void)
{
    fprintf(stderr, "[cg-lut] colour table: %llu calls used a kept result, %llu ran; %llu compared, %s\n", (unsigned long long)s_cg_hit,
            (unsigned long long)s_cg_miss, (unsigned long long)s_cg_ok, s_cg_bad ? "WRONG: off" : "all equal");
}
/* a call that has run: its results into an empty entry, or the one used longest ago, if no one reads or writes it */
static void cg_keep(const spu_context* ctx, const cg_key* k, uint64_t h, const uint8_t* was_locals)
{
    const uint8_t* const ls = ctx->ls;
    cg_ent* e = NULL; const uint32_t now = s_cg_stamp; uint32_t age = 0;
    for (uint32_t i = 0; i < CG_SETS && !(e && age == ~0u); i++) {
        const int32_t st = __atomic_load_n(&s_cg[i].state, __ATOMIC_ACQUIRE);
        const uint32_t a = st == 0 ? ~0u : now - s_cg[i].stamp;
        if (st != 1 && (!e || a > age)) { e = &s_cg[i]; age = a; }
    }
    if (!e) return;
    int32_t was = __atomic_load_n(&e->state, __ATOMIC_ACQUIRE);
    if (was == 1 || !__atomic_compare_exchange_n(&e->state, &was, 1, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return;
    if (__atomic_load_n(&e->readers, __ATOMIC_SEQ_CST)) { __atomic_store_n(&e->state, was, __ATOMIC_SEQ_CST); return; }
    e->hash = h; e->key = *k;
    memcpy(e->regs, &ctx->gpr[2], 78 * 16);
    memcpy(e->tab, ls + CG_TAB, CG_TAB_N);
    memcpy(e->locals, ls + k->r1 - CG_FRAME, CG_LOCALS);
    e->wrote = 0;
    for (uint32_t i = 1; i < CG_LOCALS / 16; i++) if (memcmp(e->locals + 16 * i, was_locals + 16 * i, 16)) e->wrote |= 1u << i;
    memcpy(e->out, ls + k->r4, CG_OUT);
    e->stamp = __atomic_add_fetch(&s_cg_stamp, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&e->state, 2, __ATOMIC_SEQ_CST);
}

static __attribute__((noinline)) int cg_lut_42f8(spu_context* ctx)
{
    cg_call* const t = &t_cg; cg_key* const k = &t->key;
    if (t->inside) { const spu_context* const c = t->inside; t->inside = NULL; if (c == ctx) return 0; }
    if (s_cg_bad || ctx->host_depth == 0 || !cg_make_key(ctx, k)) return 0;
    const uint64_t h = cg_hash(k); const uint32_t r1 = k->r1;
    uint8_t* const ls = ctx->ls;
    cg_ent* e = cg_find(k, h);
    int check = 0;
    if (e) {
        const uint64_t n = __atomic_add_fetch(&s_cg_hit, 1, __ATOMIC_RELAXED);
        e->stamp = __atomic_add_fetch(&s_cg_stamp, 1, __ATOMIC_RELAXED);
        check = n % CG_CHECK_EVERY == 0;   /* this one runs, and is compared */
        if (!check) {
            memcpy(ls + k->r4, e->out, CG_OUT);
            memcpy(ls + CG_TAB, e->tab, CG_TAB_N);
            /* the frame: the back chain, the locals it wrote, then the caller's registers as the prologue saves them */
            spu_ls_write128(ctx, r1 - CG_FRAME, ctx->gpr[1]);
            for (uint32_t i = 1; i < CG_LOCALS / 16; i++) if (e->wrote >> i & 1u) memcpy(ls + r1 - CG_FRAME + 16 * i, e->locals + 16 * i, 16);
            memcpy(&ctx->gpr[2], e->regs, 78 * 16);
            cg_release(e);
            spu_ls_write128(ctx, r1 + 0x10, ctx->gpr[0]);
            for (uint32_t i = 0; i < 7; i++) spu_ls_write128(ctx, r1 - 0x10 - 0x10 * i, ctx->gpr[80 + i]);
            spu_ls_write128(ctx, r1 - 0x80, ctx->gpr[126]);
            return 1;
        }
        cg_release(e);
    } else {
        __atomic_fetch_add(&s_cg_miss, 1, __ATOMIC_RELAXED);
    }
    /* the lifted code, as a call with the caller's own link */
    const uint32_t link = ctx->gpr[0]._u32[0], depth = ctx->host_depth;
    u128 saved[9]; saved[0] = ctx->gpr[1]; memcpy(&saved[1], &ctx->gpr[80], 7 * 16); saved[8] = ctx->gpr[126];
    uint8_t locals[CG_LOCALS]; memcpy(locals, ls + r1 - CG_FRAME, CG_LOCALS);
    t->inside = ctx;
    { const int32_t si = (int32_t)ctx->image_id; ctx->host_depth++; jobmod_875ff4359459_e3830_spu_func_000042F8(ctx); SPU_CALL_END(ctx, link, si); }
    t->inside = NULL;
    /* it came back as a call does: else (the thread is being stopped) nothing is kept or compared */
    if (ctx->host_depth != depth || (((uint32_t)ctx->pc ^ link) & SPU_LS_MASK) || ctx->gpr[0]._u32[0] != link || ctx->ls != ls ||
        memcmp(&saved[0], &ctx->gpr[1], 16) || memcmp(&saved[1], &ctx->gpr[80], 7 * 16) || memcmp(&saved[8], &ctx->gpr[126], 16) ||
        memcmp(ls + k->r3, k->set, sizeof k->set)) return 1;
    if (!check) { cg_keep(ctx, k, h, locals); return 1; }
    e = cg_find(k, h);
    if (e) {
        const int bad = memcmp(ls + k->r4, e->out, CG_OUT) || memcmp(ls + CG_TAB, e->tab, CG_TAB_N);
        cg_release(e);
        uint64_t n = 0;
        if (bad) s_cg_bad = 1; else n = __atomic_add_fetch(&s_cg_ok, 1, __ATOMIC_RELAXED);
        if (bad || (n & (n - 1)) == 0) cg_say();
    }
    return 1;
}
#endif
