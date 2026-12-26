/* EDGE's normal/tangent transform on the GPU (edge-gpu3, GOWA_EDGE_GPU_NT; host/spu/edge_gpu_light.c): three hooks put in
 * the lift by tools/edge_hooks.py, after every other hook of the same function (so they run first):
 *     J("F538/NT", "edge_gowa/gpu_nt.h", "edge_gpu_nt_f538", "0000F538", kind="entrada")
 *     J("BBC8/NT", "edge_gowa/gpu_nt.h", "edge_gpu_nt_bbc8", "0000BBC8", kind="entrada")
 *     J("9080/NT", "edge_gowa/gpu_nt.h", "edge_gpu_nt_9080", "00009080", kind="entrada_segue")
 *     J("51D0/NT", "edge_gowa/gpu_nt.h", "edge_gpu_nt_51d0", "000051D0", kind="entrada_segue")
 * F538/NT and BBC8/NT: 1 = the call is skipped (SPU_RET: the stage driver's rigid path, its calls at 0x5A14 / 0x5A4C
 * (0xF538 on the normal and the tangent, in place, by the normal matrix) and 0x5A64 / 0x5A74 (0xBBC8 normalizing
 * them), for a job the GPU pass will light); 0 = the function runs as before (GOWA_EDGE_GPU_NT=0, the default, every
 * other call site, and every job the pass would not take). 9080/NT always returns 0: the output stage's entry, where
 * a job whose calls were skipped and that the pass did not take gets them run after all (if 0xA880's or 0x73E0's hook
 * has not run them already). 51D0/NT always returns 0: the stage driver's entry, where a note no output stage
 * consumed (never expected) is dropped. */
#ifndef GOWA_EDGE_GPU_NT_H
#define GOWA_EDGE_GPU_NT_H
#include "spu_context.h"

#ifdef __cplusplus
extern "C" {
#endif

int edge_gpu_nt_f538(spu_context* ctx);
int edge_gpu_nt_bbc8(spu_context* ctx);
int edge_gpu_nt_9080(spu_context* ctx);
int edge_gpu_nt_51d0(spu_context* ctx);

#ifdef __cplusplus
}
#endif
#endif
