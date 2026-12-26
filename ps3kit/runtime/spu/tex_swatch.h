/*
 * ps3recomp - LD_TEX_SWATCH, the side of the code that writes guest memory
 *
 * The renderer watches the textures it has cached through the marks of g_spu_coh_bitmap (spu_coherency.c): guest
 * stores, SPU DMA and the vm_write* helpers test a line's mark and report the store. Code that translates a guest
 * address and writes through the host pointer (memcpy, fread, recv) does not, and a texture under such a write would
 * keep its old picture until the watch's slow re-check (LD_TEX_SWATCH_AUDIT) finds it. So such code calls
 * tex_swatch_wrote with the guest range AFTER the bytes are in memory; a write that takes long (a file read, a big
 * inflate) also calls it before, so that its half-written memory is not taken for watched. Only RSX local memory is
 * watched: for any other address this is two compares.
 *
 * It asks per line, and tells the lines that are marked, the way vm_memcpy_to does (ppu_memory.h), under the
 * lock-line lock spu_coh_notify_write expects; one call takes the marks of the line's whole 8 KB block off. Works
 * whatever LD_TEX_SWATCH is set to: with no marks there it finds none.
 */
#ifndef PS3RECOMP_TEX_SWATCH_H
#define PS3RECOMP_TEX_SWATCH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
int  spu_coh_is_reserved(uint32_t addr);
void spu_coh_notify_write(uint32_t addr);
void spu_lockline_lock_range(uint32_t ea, uint32_t n);
void spu_lockline_unlock_range(uint32_t ea, uint32_t n);
#ifdef __cplusplus
}
#endif

#define TEX_SWATCH_LO 0xC0000000ull   /* RSX local memory (cellGcmSys s_config.localAddress), its whole 256 MB window */
#define TEX_SWATCH_HI 0xD0000000ull

static inline void tex_swatch_wrote(uint32_t ea, uint64_t n)
{
    uint64_t lo = ea, hi = (uint64_t)ea + n;
    if (hi <= TEX_SWATCH_LO || lo >= TEX_SWATCH_HI || !n) return;
    if (lo < TEX_SWATCH_LO) lo = TEX_SWATCH_LO;
    if (hi > TEX_SWATCH_HI) hi = TEX_SWATCH_HI;
    /* The bytes before the look at the marks: the renderer marks first and reads the bytes after, so one of the two
     * sees the other (this also drains the write-combining buffers of a streaming copy). */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    for (uint64_t l = lo & ~127ull; l < hi; l += 128u)
        if (spu_coh_is_reserved((uint32_t)l)) {
            spu_lockline_lock_range((uint32_t)l, 128u);
            spu_coh_notify_write((uint32_t)l);
            spu_lockline_unlock_range((uint32_t)l, 128u);
        }
}

#endif /* PS3RECOMP_TEX_SWATCH_H */
