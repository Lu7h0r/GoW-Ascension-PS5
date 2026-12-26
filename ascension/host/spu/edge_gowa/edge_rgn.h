/* v01.01: the EDGE geometry job (jobmod_7868e9b847d1, image 218) from its main function to its return. The largest job
 * of a frame, and only SPUs 0-3 may run it.
 *
 * The job manager loads the module to 0x4000 and enters it at 0xAD98; 0x5110 and 0x51B0 set it up and end in a branch to
 * 0x44E0. From there one job is one mesh segment: its descriptor and tables (0x51D0), the fetches of its streams with
 * their tag waits, the space in the frame's output buffer (0x9080, 0x88B0, 0x4030), the vertex programs the job brings
 * with it (called through a register), the vertex and index loops, and the commands and reports it writes back. The
 * loops had natives already, inside lifted functions (hooks of kind "antes"). What was left was spread thin: about 50
 * lifted functions with their channel writes, calls and interrupt switches, and the runtime between them.
 *
 * The native: edge_rgn_gen.h is 0x44E0 with what it calls (48 functions, 5,700 instructions) made again by
 * tools/spu_region.py from the same instructions: words in plain variables, plain loads and stores, C calls, no steps
 * of the runtime between, all channel commands as they were and in the same order. Left lifted and called, because their
 * loops' natives work on the context's registers: 0x73E0, 0xF538, 0xA880, 0xBBC8, 0xE550, 0xD618, 0xDCB0, 0xCC98, 0x9A60
 * (--direct: by their C names, so their hooks run), and what the job calls through a register (--icall): the vertex
 * programs and the job manager's callbacks. The stage driver's hooks read registers of their callers (0xF538: 0, 3 to 6,
 * 81, 84, 86, 89; 0xA880: 86, 87, 92; 0x73E0: 3 to 14): those are given to them and put back at the end. Its two hooks at
 * the entries of 0x51D0 and 0x9080 (edge_gpu_nt_51d0, edge_gpu_nt_9080) are called at the entries of the region's own.
 *
 * Dead, and not as the lifted code leaves it: the volatile registers (2, 4 to 79) and the stack below the stack pointer.
 * The code after the return (the job manager's, 0xAE44) reads registers 1, 126 and 80 to 82 and a channel. Register 3 is
 * written whole. pc at an assertion (stop) is another one; the assertion still stops the job.
 *
 * It declines (and the lifted code runs) when the stack pointer is not a multiple of 16, one of the module's constants
 * that are built in is not as in the game, the runtime's journal is on, or in the check build's comparison mode
 * (GOWA_EDGE=2: the transfers would be done twice; the hooks inside the lifted functions still compare).
 *
 * A pending SPU interrupt is taken in the lifted functions the region calls, or at the first transfer after it.
 *
 * Off: GOWA_EDGE_OFF=JOB, or live with the lab's "edge disable JOB". Test: tests/run_edge_rgn.sh (its REGEN=1 has the
 * command line that made edge_rgn_gen.h). */
#ifndef GOWA_EDGE_RGN_H
#define GOWA_EDGE_RGN_H
#include "spu_region.h"
/* the stage driver (edge_gpu_light.c), GOWA_EDGE_NT */
int edge_gpu_nt_51d0(spu_context* ctx);
int edge_gpu_nt_9080(spu_context* ctx);
#include "edge_rgn_gen.h"
#if EDGE_NATIVE_CHECK
#define EDGE_RGN_COMPARING() (g_edge_mode == 2)
#else
#define EDGE_RGN_COMPARING() 0
#endif
static int edge_rgn_44e0(spu_context* ctx) { return EDGE_RGN_COMPARING() ? 0 : ergn_run(ctx); }
#endif
