/* v01.01: the scheduler policy's sort (jobmod_23a470ab7f23, workload 2: 0x57B0 with its comparison 0x4080, 0x4040), made by
 * tools/spu_region.py (w2_sort_gen.h; tests/run_w2_sort.sh has the command line).
 *
 * 0x57B0 is a sort of 16-byte entries, first (r3) to last (r4), with a depth (r5) and a comparison (r6): parts by a middle
 * entry, heaps when the depth runs out, short runs by insertion. The game sorts 2 to 6 entries at a time and compares with
 * 0x4080: two entries by the places of their groups in a tree (0x2F1A0 has the table), else by their numbers. In the
 * lifted code each comparison is an indirect call through the runtime; here it is a C call. The comparisons are done in
 * the same order with the same results, so entries that compare equal end where they did.
 *
 * Another comparison than 0x4080 is called as lifted code, and so is the sort's call of itself (long arrays), whose hook
 * is this native again. No channel commands. Dead at the return, and not as the lifted code leaves them: the volatile
 * registers (2, 4 to 79) and the stack below the stack pointer; the sort's one caller (0x4598) reads none of them.
 *
 * Declines when the stack pointer is not a multiple of 16 or the runtime's journal is on. A pending interrupt is taken at
 * the lifted code's next transfer. Off: GOWA_EDGE_OFF=W2/57B0, or live "edge disable W2/57B0". Test: tests/run_w2_sort.sh */
#ifndef GOWA_W2_SORT_H
#define GOWA_W2_SORT_H
#include "spu_region.h"
#include "w2_sort_gen.h"
/* the hook. Not in the check build's comparison mode (GOWA_EDGE=2): the dead registers would count as differences */
#if EDGE_NATIVE_CHECK
#define W2SRT_COMPARING() (g_edge_mode == 2)
#else
#define W2SRT_COMPARING() 0
#endif
static int w2_sort_57b0(spu_context* ctx) { return W2SRT_COMPARING() ? 0 : w2srt_run(ctx); }
#endif
