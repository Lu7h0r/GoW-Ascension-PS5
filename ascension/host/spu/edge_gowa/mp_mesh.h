/* MeshProc's work on one mesh (jobmod_c182d6c5c49d, workload of the frame's graph): 0x4A18 with what it calls, for its one
 * caller, the loop over a batch's meshes (0x63E8, call at 0x6444).
 *
 * The job turns the meshes the animation has made visible into the records and jobs EDGE works on. 0x4A18 takes one mesh
 * (a record of 96 bytes, r4) and writes its job's record (112 bytes and more, r5): flags as single bits and shift counts
 * into words (0x4E18 on), addresses and sizes, optional parts by the flags, then the mesh's index streams' sizes and a
 * search in two small tables of its own (0x3FC8 and 0x40F8 from 0x4A88: the last 19 and 26 keys). Up to three transfers
 * of 64 bytes (0x7448) and a wait. Nearly all of it is single words read and written, each a quadword and a shuffle on the
 * SPU; about four fifths of the module's own samples.
 *
 * The native: mp_mesh_gen.h is the whole of 0x4A18 made again by tools/spu_region.py from the same instructions, as
 * rj11_batch.h's: words and halves in plain variables, the channel commands and interrupt switches as they were and in the
 * same order, the heqi assertions stop the job as before.
 *
 * Dead, and not as the lifted code leaves it: the volatile registers (2 to 79) and the stack below the stack pointer. The
 * caller sets what it reads of them after the return (0x6448 on). A part of the record is built on the stack and copied out
 * whole (0x5D50); 5 bytes of it are padding that nothing sets, so they carry what the stack held before: in the native too,
 * but what is on the stack differs where the lifted code has saved registers.
 *
 * It declines (and the lifted code runs) when the stack pointer is not a multiple of 16, a built-in constant of the module
 * is not as in the game, or the runtime's journal is on. A pending SPU interrupt is taken at the lifted code's next
 * transfer after the native, not inside.
 *
 * Off: GOWA_EDGE_OFF=MP, or live with the lab's "edge disable MP/4A18". Test: tests/run_gj.sh (its REGEN=1 has the command
 * line that made the header). */
#ifndef GOWA_MP_MESH_H
#define GOWA_MP_MESH_H
#include "spu_region.h"
#include "mp_mesh_gen.h"
/* not in the check build's comparison mode: it runs native and lifted code after each other, the transfers twice */
#if EDGE_NATIVE_CHECK
#define MP_COMPARING() (g_edge_mode == 2)
#else
#define MP_COMPARING() 0
#endif
static int mp_mesh(spu_context* ctx) { return MP_COMPARING() ? 0 : mp_run(ctx); }
#endif
