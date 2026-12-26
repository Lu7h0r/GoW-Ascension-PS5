/* RenderJobs (jobmod_636f5313aac6, 0x13560 bytes at 0x4000): the job's whole work, 0xC228 with all
 * it calls, and the clearing of its zeroed data, 0x14DEC.
 *
 * The job starts at 0x14CF8, clears 0x351A0 to 0x37380, loads its context (0x14828) and calls 0xC228 once, from 0x149DC;
 * after it, it calls the context's functions for its tags and ends. 0xC228 goes through a list of commands (the switch at
 * 0xD5E0, four targets): 0xE2B0 and 0xBCE0 (0x6A08, then 0xB010, which calls 0x8338, 0x12CE8, 0x12380 and the small
 * functions from 0x15230 to 0x17160 that append RSX commands), 0xDA00, and transfers with tag waits, some through twelve
 * caches (0x11540 and its functions from 0xE720 to 0x11168). The RSX's commands go into a buffer in the local store and
 * are sent by 0x45F8, which waits for room (it GETs the RSX's read pointer, with 0x14C88 as the pause between); 0x52C8 is
 * that function as the command context's callback, called through a pointer at 0x41B8 and 0x14F5C. Two thirds of the
 * job's samples in the fight are lifted instructions, spread thin: single words and halves loaded and stored, each a
 * quadword; no loop stands out (the largest, 0x6D90 in 0x6A08, has a native in the lifted code, RJ/6D90, and is a plain
 * scalar loop here).
 *
 * RJ/C228: rj_main_gen.h is 0xC228 with all it calls (81 functions) made again by tools/spu_region.py from the same
 * instructions: words and halves in plain variables and plain loads and stores, C calls, no steps of the runtime between;
 * the float operations and all channel commands as they were, in the same order, so the PUTs of the RSX's commands and of
 * what they refer to come as they did. The callback is called directly when the pointer is 0x52C8 (what 0x4188 stores
 * there), else the lifted code runs it. The heqi assertions stop the job as in the lifted code.
 *
 * Dead, and not as the lifted code leaves it: the volatile registers (2, 4 to 79) and the stack below the stack pointer.
 * The code after the call (0x149E0 to 0x14A94, then 0x14DA4 to 0x14DE0) reads of them only what it has set. r3 is written
 * whole, the link's place in the caller's frame (16(sp)) is written.
 *
 * It declines (and the lifted code runs, with RJ/6D90 and RJ/6CF0) when the stack pointer is not a multiple of 16, one of
 * the module's constants that are built in is not as in the game, or the runtime's journal is on. A pending SPU interrupt
 * is taken at the lifted code's next transfer after the native, not inside: a job's length later at most.
 *
 * RJ/14DEC: the clearing loop, every pass but the last (the lifted loop runs that one, and leaves the registers).
 *
 * Off: GOWA_EDGE_OFF=RJ (both, and RJ/6D90, RJ/6CF0), or live with the lab's "edge disable RJ/C228" (RJ/14DEC). Test:
 * tests/run_rjobs.sh (its REGEN=1 has the command line that made the generated header). */
#ifndef GOWA_RJ_MAIN_H
#define GOWA_RJ_MAIN_H
#include "spu_region.h"
#include "rj_main_gen.h"
/* the hook. Not in the check build's comparison mode (GOWA_EDGE=2): it runs native and lifted code after each other, and
 * the transfers would be done twice */
#if EDGE_NATIVE_CHECK
#define RJM_COMPARING() (g_edge_mode == 2)
#else
#define RJM_COMPARING() 0
#endif
static int rj_c228(spu_context* ctx) { return RJM_COMPARING() ? 0 : rjm_run(ctx); }

/* 0x14DEC's pass: LS[r3 + r126] = r5; r3 += 16; r6 = r4 > r3 (signed). Declines unless r5 is 0 and the places are inside
 * the local store (no wrap). */
static int rj_14dec(spu_context* ctx)
{
    u128* g = ctx->gpr;
    const uint32_t r3 = g[3]._u32[0], r4 = g[4]._u32[0], at = (r3 + g[126]._u32[0]) & ~15u;
    if ((int32_t)r3 < 0 || (int32_t)r4 <= (int32_t)r3 || r4 > 0x40000u || r4 - r3 <= 16u) return 0;
    if (g[5]._u32[0] | g[5]._u32[1] | g[5]._u32[2] | g[5]._u32[3]) return 0;
    const uint32_t n = ((r4 - r3 + 15u) >> 4) - 1u;   /* all passes but the last */
    if (at >= 0x40000u || at + 16u * n > 0x40000u) return 0;
    memset(ctx->ls + at, 0, 16u * n);
    for (int i = 0; i < 4; i++) g[3]._u32[i] += 16u * n;
    return 1;
}
#endif
