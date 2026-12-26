/* The game's job manager (Wws, a SPURS policy module: raw SPU code at 0x0077CA80, LS 0xA00 to 0x3A00, image 5) without the
 * steps of the lifted code (v01.06). It ran as 230 lifted functions of a few instructions each, with a transfer of the
 * runtime between any two, and its interrupt handler (one or two a job) kept and gave back 77 registers through a routine it
 * writes itself, inside the runtime's own copy of the register file. About 17% of the time of the SPUs that do geometry.
 *
 * Two flows, made from the same instructions (pm_irq_gen.h, pm_main_gen.h; tools/spu_flow.py lays every subroutine out where
 * it is called, tools/spu_region.py makes the C):
 *   the interrupt   0x2390 to 0xA90: list stalls, tag groups, the next job's commands. gowa_pm_irq, asked by the runtime when
 *                   an interrupt is about to be taken (spu_drain.c, g_spu_irq_native). The interrupted code's registers are
 *                   not touched at all; the routine at LS 0x3FEC0 and its room (0x3F9C0 to 0x3FE80) stay as they were
 *   between jobs    from the main loop (0x2CD0) to the next job's start (0x3364), from its return (0x3368) round again, and
 *                   out where the module gives the SPU back (0x2DB0, lifted). pm_loop, a hook at the entry of 0x2CD0
 * All channel commands are the same and in the same order. The module lets interrupts in at three places outside of jobs
 * (0x2350, 0x2DA0, 0x2964: on and off again); there the first flow is called from the second. After a job's return they are
 * on until the next of these; the lifted code looked for one at each transfer there, this waits for the next place.
 * Left lifted: what jobs call themselves (0x16F0 to 0x1B80), the start and the end.
 *
 * Off: GOWA_EDGE_OFF=PM, or the lab's "edge disable PM" (then neither runs: a flow on its way finishes). Not run while the
 * runtime's journal is on. Test: edge_gowa/tests/run_pm.sh. */
#ifndef GOWA_PM_NATIVE_H
#define GOWA_PM_NATIVE_H
extern void spu_halt(spu_context*);
extern uint32_t spu_rchcnt(spu_context*, uint32_t);
#include "spu_region.h"
int gowa_pm_irq(spu_context* ctx);     /* pm_native.c */
int gowa_pm_is(const spu_context* ctx);
/* the module lets interrupts in, and shuts them out again */
static inline __attribute__((always_inline)) void pmm_08000(spu_context* ctx, uint8_t* ls)
{ (void)ls; ctx->int_enable = 1; while (__builtin_expect(SPU_X_IRQ(ctx), 0)) if (!gowa_pm_irq(ctx)) break; ctx->int_enable = 0; }
#ifndef PM_JOB
#define PM_JOB(ctx) do { \
        const uint32_t _tg = (ctx)->gpr[5]._u32[0]; (ctx)->gpr[0] = spu_link(0x3368); const int32_t _si = (int32_t)(ctx)->image_id; \
        (ctx)->int_enable = 1; (ctx)->pc = _tg; (ctx)->host_depth++; spu_indirect_branch(ctx); SPU_CALL_END(ctx, 0x3368, _si); } while (0)
#endif
#include "pm_main_gen.h"
static __attribute__((noinline)) int pm_loop(spu_context* ctx)
{
    if (ctx->gpr[1]._u32[0] & 15u || g_spu_iojrn_ever || !gowa_pm_is(ctx)) return 0;
    pmm_run_10000(ctx);
    while (ctx->gpr[48]._u32[0] == 1u) { PM_JOB(ctx); pmm_run_12890(ctx); }
    return 1;
}
#endif
