/* EDGE's lighting on the GPU, the output piece's F16 trim (edge-gpu3, GOWA_EDGE_GPU_TRIM; host/spu/edge_gpu_light.c):
 * for a job GOWA_EDGE_GPU=2 took, ids 28-30 of every vertex but vertex 0 (which carries the mark) are not the stage's:
 * the stage was skipped, so those arrays hold whatever the local store held, and the GPU pass writes slots 8, 14 and
 * 15 of every vertex of the job's draws over them. The 54-byte packer (plugin 0x74C580, otavix's pl_0074C580_nativo)
 * then converts them to F16 for nothing; asked here with the three arrays it found (ids 28, 29, 30), this says 1 when
 * they are the arrays of the job 0x73E0's hook just took on this SPU context and vertex 0 still holds that job's mark
 * (the note is used once): the packer then packs ids 28-30 for its first two vertexes only and leaves bytes 36-53 of
 * the others as the output buffer had them (stale either way). 0: pack as always (the switch off, the default; any
 * other job). Weak, so a build without edge_gpu_light.c packs as always. */
#ifndef GOWA_EDGE_GPU_TRIM_H
#define GOWA_EDGE_GPU_TRIM_H
#include <stdint.h>
#include "spu_context.h"

#ifdef __cplusplus
extern "C" {
#endif

extern int edge_gpu_trim_pl74(spu_context* ctx, uint32_t a28, uint32_t a29, uint32_t a30) __attribute__((weak));
static inline int egl_trim_pl74(spu_context* ctx, uint32_t a28, uint32_t a29, uint32_t a30)
{
    return edge_gpu_trim_pl74 ? edge_gpu_trim_pl74(ctx, a28, a29, a30) : 0;
}

#ifdef __cplusplus
}
#endif
#endif
