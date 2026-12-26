/* v01.01: RenJob9 (jobmod_78608e19aeca, workload 9, tag d9), all of it but its entry: 0x8448 with all it calls, one native.
 * The main thread waits for this job at the start of the frame.
 *
 * The job makes a view's list of what is drawn: it takes objects from a shared counter, brings each one's records with GETs
 * (0x4F08, 0x48D0, 0x7580, 0x8120), builds its skeleton's matrices (0xA924, 0xAADC, 0xB7F8), says which of them changed
 * (0x5E68), tests its parts against the view's sphere and flags (0x5BF8), finds its lights (0x6FE8) and sends the results.
 *
 * rj9_job_gen.h is all of that made again from the same instructions by tools/spu_region.py (its comment says how): plain
 * variables, C calls, no steps of the runtime between, the float operations and all channel commands as they were and in
 * their order (GETs, PUTs, atomics, tag waits). The five loops v00.97 and v01.00 have natives for (rj9_cull.h, rj9_loops.h) are the
 * same code here with the registers as arguments (rj9_job_loops.h). The three functions of the policy module it calls
 * through registers (0x17B8 and 0x17C0: a tag taken and given back; 0x17E0: the queue's next job) run as lifted code, and so
 * does any callback at 0x46CC that is none of the five seen in the game.
 *
 * It takes the place of R9/5CC8, A924, AADC, 5E68 and 6FE8: those run when this one is off.
 *
 * Dead, and not as the lifted code leaves it: the volatile registers (2, 4 to 79) and the stack below the stack pointer.
 * 0x8448 has one call, from 0xB7A4: the code after it (0xB7A8) loads r0 and r126 from its frame and returns to 0xBBEC, which
 * reads none of them before it sets them. The link's place in the caller's frame (16(sp)) is written.
 *
 * It declines (the lifted code runs) when the stack pointer is not a multiple of 16, one of the module's constants that are
 * built in (0xBE20 .. 0xC120) is not as in the game, or the runtime's journal is on. A pending SPU interrupt is taken at
 * the lifted code's next transfer after the native, not inside.
 *
 * Off: GOWA_EDGE_OFF=R9/8448, or live "edge disable R9/8448" (GOWA_EDGE_OFF=R9: the loops' natives too). Test:
 * tests/run_rj9_job.sh (its REGEN=1 has the command line that made the header). */
#ifndef GOWA_RJ9_JOB_H
#define GOWA_RJ9_JOB_H
#include "spu_region.h"
#include "rj9_job_loops.h"
#include "rj9_job_gen.h"
/* the hook. Not in the check build's comparison mode (GOWA_EDGE=2): it runs native and lifted code after each other, and
 * the transfers and the atomics would be done twice */
#if EDGE_NATIVE_CHECK
#define RJ9J_COMPARING() (g_edge_mode == 2)
#else
#define RJ9J_COMPARING() 0
#endif
static int rj9_job_8448(spu_context* ctx) { return RJ9J_COMPARING() ? 0 : rj9j_run(ctx); }
#endif
