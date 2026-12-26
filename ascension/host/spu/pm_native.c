/* The job manager's interrupt handler (pm_native.h), and whether the module in the local store is the one it was made from. */
#if __has_include("edge_gowa/pm_irq_gen.h")   /* made from the game (tools/spu_flow.py, tools/spu_region.py): without it the lifted module runs */
#include <string.h>
#include "spu_context.h"
#include "spu_iojrn.h"
#include "../../../ps3kit/runtime/spu/spu_helpers.h"
extern void spu_halt(spu_context*);
extern uint32_t spu_rchcnt(spu_context*, uint32_t);
#include "spu_region.h"
static inline void pmi_08000(spu_context* ctx, uint8_t* ls) { (void)ctx; (void)ls; }   /* (the handler has no such place) */
#include "edge_gowa/pm_irq_gen.h"
#include "edge_hook.h"
extern int (*volatile g_spu_irq_native)(spu_context*, uint32_t);   /* spu_drain.c */
int edge_hook_id(const char* name);
int gowa_pm_is(const spu_context* ctx)   /* 32 bytes of its code, by a sum */
{
    uint64_t w[4], h = 0; memcpy(w, ctx->ls + 0x2390, 16); memcpy(w + 2, ctx->ls + 0x1BA4, 16);
    for (int k = 0; k < 4; k++) { h = (h ^ w[k]) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; }
    return h == 0x89FA856F3F5C5790ull;
}
int gowa_pm_irq(spu_context* ctx)
{
    ctx->int_enable = 0;
    __m128i out; pmi_10000(ctx, ctx->ls, ctx->gpr[1]._u32[0], spu_xld(ctx, 80), spu_xld(ctx, 81), &out);
    ctx->int_enable = 1;
    return 1;
}
/* an interrupt is about to be taken (spu_take_interrupt), to the branch target at LS 0 */
static int pm_irq_hook(spu_context* ctx, uint32_t target)
{
    static int s_id = -2; int id = s_id;
    if (id == -2) s_id = id = edge_hook_id("PM/2CD0");
    if (target != 0xA2Cu || id < 0 || EDGE_OFF(id) || ctx->gpr[1]._u32[0] & 15u || !gowa_pm_is(ctx)) return 0;
    return gowa_pm_irq(ctx);
}
__attribute__((constructor)) static void pm_irq_register(void) { g_spu_irq_native = pm_irq_hook; }
#endif
