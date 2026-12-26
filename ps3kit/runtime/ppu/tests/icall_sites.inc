/* The call sites of test_ppu_icall_inline.cpp, as the lifted sources have them; built twice (SITES=a: with
 * PPU_ICALL_INLINE, b: without it) by tools/test_ppu_icall_inline.py. */
#define PPU_LEAN_STORES 1
#include "ppu_recomp.h"
extern "C" void ps3_indirect_call(ppu_context* ctx);   /* as in each lifted file, after the header */
extern "C" void ps3_indirect_call_to(ppu_context* ctx, uint32_t target);
#define CAT2(a, b) a##b
#define CAT(a, b) CAT2(a, b)
#define N(x) CAT(CAT(x, _), SITES)
extern "C" uint32_t t_step(ppu_context* ctx, int id);   /* the script: 0 done, 1 call, 2 tail call pending, 3 blrl */
extern "C" void t_seen(ppu_context* ctx, int id);

/* A guest function: note the call, then do what the script says. Each has call sites of its own. */
#define BODY(id) \
void N(tf##id)(ppu_context* ctx) \
{ \
    uint64_t sp = ctx->gpr[1]; ctx->gpr[1] = sp - 112; \
    t_seen(ctx, id); \
    for (;;) { \
        uint32_t k = t_step(ctx, id); \
        if (k == 0) break; \
        if (k == 1) { ctx->lr = 0x1000 + id; if (1) { ps3_indirect_call(ctx); } ctx->gpr[14 + (id & 7)] += ctx->gpr[3]; } \
        if (k == 2) { ctx->gpr[1] = sp; return; } \
        if (k == 3) { ctx->lr = 0x2000 + id; ps3_indirect_call_to(ctx, (uint32_t)ctx->gpr[12]); ctx->gpr[14 + (id & 7)] ^= ctx->gpr[3]; } \
        if (k == 4) { ctx->lr = 0x3000 + id; { ps3_indirect_call(ctx); ctx->gpr[22] = ctx->gpr[3] * 3; } } \
    } \
    ctx->gpr[1] = sp; \
    ctx->gpr[3] = ctx->gpr[3] * 31 + id; \
}
#define B8(d) BODY(d##0) BODY(d##1) BODY(d##2) BODY(d##3) BODY(d##4) BODY(d##5) BODY(d##6) BODY(d##7)
B8(1) B8(2) B8(3) B8(4) B8(5) B8(6) B8(7) B8(8)
#define P8(d) N(tf##d##0), N(tf##d##1), N(tf##d##2), N(tf##d##3), N(tf##d##4), N(tf##d##5), N(tf##d##6), N(tf##d##7),
extern "C" { extern void (*const N(t_fns)[64])(ppu_context*); 
void (*const N(t_fns)[64])(ppu_context*) = { P8(1) P8(2) P8(3) P8(4) P8(5) P8(6) P8(7) P8(8) }; 
void N(t_root)(ppu_context* ctx) { ps3_indirect_call(ctx); } }

/* The measurement: SITES_N places, one after the other, each a call of its own (a vtable call: the target out of
 * guest-like memory, as a load), like a frame's worth of the game's code between two visits of one place. */
extern "C" uint32_t b_tgt[4096];
#define C1(i) ctx->ctr = b_tgt[(n) + (i)]; ctx->lr = i; if (1) { ps3_indirect_call(ctx); }
#define C4(i) C1(i) C1((i) + 1) C1((i) + 2) C1((i) + 3)
#define C16(i) C4(i) C4((i) + 4) C4((i) + 8) C4((i) + 12)
#define C64(i) C16(i) C16((i) + 16) C16((i) + 32) C16((i) + 48)
#define BLK(k) static __attribute__((noinline)) void N(blk##k)(ppu_context* ctx) { enum { n = (k) * 64 }; C64(0) }
#define BLK8(d) BLK(d##0) BLK(d##1) BLK(d##2) BLK(d##3) BLK(d##4) BLK(d##5) BLK(d##6) BLK(d##7)
BLK8(1) BLK8(2) BLK8(3) BLK8(4)
#define Q8(d) N(blk##d##0), N(blk##d##1), N(blk##d##2), N(blk##d##3), N(blk##d##4), N(blk##d##5), N(blk##d##6), N(blk##d##7),
static void (*const N(blks)[32])(ppu_context*) = { Q8(1) Q8(2) Q8(3) Q8(4) };
extern "C" void N(b_run)(ppu_context* ctx, int blocks) { for (int i = 0; i < blocks; i++) N(blks)[i](ctx); }
#define L1(id) static __attribute__((noinline)) void N(lf##id)(ppu_context* ctx) { ctx->gpr[3] += ctx->gpr[4] ^ id; ctx->gpr[5] = ctx->gpr[3] >> 3; }
#define L8(d) L1(d##0) L1(d##1) L1(d##2) L1(d##3) L1(d##4) L1(d##5) L1(d##6) L1(d##7)
L8(1) L8(2) L8(3) L8(4)
#define R8(d) N(lf##d##0), N(lf##d##1), N(lf##d##2), N(lf##d##3), N(lf##d##4), N(lf##d##5), N(lf##d##6), N(lf##d##7),
extern "C" { extern void (*const N(b_leaf)[32])(ppu_context*);
void (*const N(b_leaf)[32])(ppu_context*) = { R8(1) R8(2) R8(3) R8(4) }; }
