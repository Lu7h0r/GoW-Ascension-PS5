/* v01.01: the joints job (jobmod_1bdd67b54c3b, tag ca), all of it but its entry: 0xAE90 with all it calls, one native.
 *
 * The job moves what hangs: per object a set of points held together by distances, tied to the joints of a skeleton and kept
 * out of capsules and spheres. 0xAE90 gets the object's tables (commands and tag waits at 0xB1AC .. 0xB7C4), takes the
 * matrices from the joints (0x9F48; 0xA588: a matrix from two keys, 0x53E0 with its quaternion), then does the
 * steps, 0x8DC0 once or more: the points the joints carry (0x73E0), those drawn to them (0x5720), the shapes' places
 * (0x7CD0, 0x86A0), the motion (0x5890), the contacts (0x6EA8, 0x4450), the constraints (0x7130: 0x59C0 for the distances,
 * 0x40B8 for the angles, each a few times), and turns the points into the joints' matrices (0x7770) and sends them.
 *
 * jnt_step_gen.h is all of that made again from the same instructions by tools/spu_region.py (its comment says how):
 * plain variables, C calls, no steps of the runtime between, the float operations and all channel commands as they were
 * and in their order. The hot loops in it are by hand, eight floats at a time (jnt_loops.h), each with its own tests of
 * the input; what does not pass goes through the loop as translated. The job's indirect branches (at 0xB830, 0xB904 ..)
 * are its switches of the interrupts. 0x8FE0, another kind of object's part of 0x9F48, stays lifted and is called: it is in
 * none of the captured states nor in the profile of the fight, so its translation could not be tested.
 *
 * It takes the place of G6/9FB8, 53E0, A588, 5C40, 4138, 4ED0 and 7520: those run when this one is off.
 *
 * Dead, and not as the lifted code leaves it: the volatile registers (2, 4 to 79) and the stack below the stack pointer.
 * 0xAE90 has one call, from 0xBEA4: the code after it (0xBEA8) loads r3 from its own frame, calls two functions of the
 * scheduler with it and returns; it reads none of them before it sets them. Inside, the frames of the functions are not written but for what is read of them, so a made index
 * that points a read at a dead frame finds other bytes there than with the lifted code (tests/test_job.c counts such runs).
 *
 * It declines (the lifted code runs) when the stack pointer is not a multiple of 16, one of the module's constants that are
 * built in (0xC1B0 .. 0xC3E0) is not as in the game, or the runtime's journal is on. A pending SPU interrupt is taken at
 * the lifted code's next transfer after the native, not inside.
 *
 * Off: GOWA_EDGE_OFF=G6/AE90, or live "edge disable G6/AE90". Test: tests/run_jnt.sh (its REGEN=1 has the command line that
 * made the header). */
#ifndef GOWA_JNT_STEP_H
#define GOWA_JNT_STEP_H
#include "spu_region.h"
static __attribute__((noinline)) void jnt_0A588(spu_context* ctx, uint8_t* ls, uint32_t r3_in, uint32_t r4_in, __m128i r5_in);
#include "jnt_loops.h"
#include "jnt_step_gen.h"
/* the hook. Not in the check build's comparison mode (GOWA_EDGE=2): it runs native and lifted code after each other, and
 * the transfers would be done twice */
#if EDGE_NATIVE_CHECK
#define JNT_COMPARING() (g_edge_mode == 2)
#else
#define JNT_COMPARING() 0
#endif
static int jnt_ae90(spu_context* ctx) { return JNT_COMPARING() ? 0 : jnt_run(ctx); }
#endif
