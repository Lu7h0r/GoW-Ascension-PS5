/* v01.00: RenJob11's work on a batch (jobmod_11086673f514, workload 11): 0xB660 with all it calls, and 0x8908 for its
 * other callers. The main thread waits for this job at the end of the frame's graph.
 *
 * The job builds the draw commands. Its outer loop (0xF6E8) takes the batches one by one: it waits for their transfers
 * (0x8908, a staging area with tags) and calls 0xB660 on each, one of its 5 calls, from 0xFDE4. 0xB660 reads the batch's
 * materials and objects, finds each object's lights (0xAD80; 0x7A18 tests them against its bounds; 0xA040 packs new ones
 * and sends them, with places from an atomic counter: 0x103A8), their fade (0x8578), groups the primitives into draw
 * records of 144 bytes (0xBDE8 on), counts the space, and writes the command records and sends them (0xCBD0 on). About
 * half of the job's time is in there, spread thin: 5,000 instructions, most of them loads and stores of single words
 * and halves (each a quadword, on the SPU), ~10 us a batch on the PC, no loop that stands out.
 *
 * The natives: rj11_batch_gen.h is the whole of 0xB660 made again by tools/spu_region.py from the same instructions:
 * words and halves in plain variables and plain loads and stores, C calls, no steps of the runtime between, the float
 * operations and all channel commands as they were, in the same order (a GETLLAR/PUTLLC loop, list PUTs, GETs, tag waits).
 * 0x7A18 is by hand (rj11_7a18.h). The heqi assertions stop the job as in the lifted code. 0x4678 (rare; it takes a
 * callback) stays lifted and is called. rj11_tags_gen.h is 0x8908 with its calls, for the outer loop (0xFB24, 0xFDCC,
 * 0xFE1C); inside 0xB660 the block has its own.
 *
 * Dead, and not as the lifted code leaves it: the volatile registers (2, 4 to 79) and the stack below the stack pointer.
 * The code after the four outer calls (0xFDE8, 0xFB28, 0xFDD0, 0xFE20) and the functions it calls read of them only r3,
 * which is written whole, before they set them. The link's place in the caller's frame (16(sp)) is written.
 *
 * They decline (and the lifted code runs) when the stack pointer is not a multiple of 16, one of the module's constants
 * that are built in is not as in the game, or the runtime's journal is on. A pending SPU interrupt is taken at the
 * lifted code's next transfer after the native, not inside.
 *
 * Off: GOWA_EDGE_OFF=R11, or live with the lab's "edge disable R11/B660" (R11/8908). Test: tests/run_rj11.sh (its REGEN=1
 * has the command lines that made the two headers). */
#ifndef GOWA_RJ11_BATCH_H
#define GOWA_RJ11_BATCH_H
#include "spu_region.h"
#include "rj11_7a18.h"
#include "rj11_batch_gen.h"
#include "rj11_tags_gen.h"
/* the hooks. Not in the check build's comparison mode (GOWA_EDGE=2): it runs native and lifted code after each other, and
 * the transfers and the atomic counter would be done twice */
#if EDGE_NATIVE_CHECK
#define RJ11_COMPARING() (g_edge_mode == 2)
#else
#define RJ11_COMPARING() 0
#endif
static int rj11_b660(spu_context* ctx) { return RJ11_COMPARING() ? 0 : rj11b_run(ctx); }
static int rj11_8908(spu_context* ctx) { return RJ11_COMPARING() ? 0 : rj11t_run(ctx); }
#endif
