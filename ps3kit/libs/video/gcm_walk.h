/*
 * ps3recomp - the FIFO walker's own cache line, and what cellGcmSys.c (the walk) and rsx_live_draw.c (the live
 * engine) share of the walk's register-resident loop (W2_FRUN, rsx_fifo_run.h).
 */
#ifndef PS3RECOMP_GCM_WALK_H
#define PS3RECOMP_GCM_WALK_H

#include "ps3emu/ps3types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* What only the walking thread writes, in one 64-byte line of its own. v00.98 had moved the read position alone;
 * the others still sat beside words of other threads (nm of v99a):
 *   method_ea   0x8C4D068, the line of s_gcm_pumping, which every PPU thread locks at its pump: written per FIFO word;
 *   vx_skips    0x8C67F50, the line of g_occl_rdiag_fn, which every SPU DMA reads: written per ZPASS report.
 * last_ring and tr_i are written with getoff for every packet. The old names stay as macros (cellGcmSys.c has the
 * s_ ones). No switch: a layout. */
typedef struct __attribute__((aligned(64))) gcm_walk_line {
    u32 getoff;                    /* IO offset of the packet being walked (s_fifo_getoff) */
    u32 method_ea;                 /* guest EA of the method argument being dispatched (g_gcm_method_ea) */
    u32 last_ring;                 /* last offset below put the walker consumed (s_last_ring_off) */
    u32 tr_i;                      /* headers read so far: the step trace's index (s_tr_i) */
    volatile long long vx_skips;   /* ZPASS reports that joined no vertex conversion (g_gcm_vx_report_skips) */
    u8 pad_[64 - 4 * 4 - 8];
} gcm_walk_line;
typedef char gcm_walk_line_is_one_line[sizeof(gcm_walk_line) == 64 ? 1 : -1];
extern gcm_walk_line g_gcm_walk_line;   /* cellGcmSys.c */
#define g_gcm_method_ea       (g_gcm_walk_line.method_ea)
#define g_gcm_vx_report_skips (g_gcm_walk_line.vx_skips)

/* GET_REPORTs the walker has executed (SPU_PCWATCH's trigger; defined by runtime/spu/spu_interp.c, padded the same way). */
struct gcm_report_count_line { volatile long v; char pad_[64 - sizeof(long)]; };
extern struct gcm_report_count_line g_gcm_report_count_line;

/* W2_FRUN: what the loop needs of the walk (cellGcmSys.c fills it once). */
typedef struct gcm_frun_ctx {
    const u16* io_page;            /* IO page (1 MB) -> EA page, 0xFFFF: not mapped (s_ea_address_table) */
    u32* tr_off; u32* tr_w;        /* the step trace, 64 entries */
    int  oc_clear;                 /* 0x17C8 is rsx_live_draw_method alone (GCM_ZPASS_INC not set) */
    int  (*report)(u32 arg, u32 dea);   /* 0x1800: 1 the word is done, 0 nothing was done and the walk's own code takes it */
} gcm_frun_ctx;

/* W2_FRUN=0 the packet-by-packet walk alone; 1 (default) the loop; 2 the walk as with 0 and the loop beside it on a
 * copy of the registers, compared ([frun] line). May be changed at any moment. */
extern volatile int g_w2_frun;
int  rsx_live_draw_fifo_run(const gcm_frun_ctx* c, u32 put, int budget);
void rsx_live_draw_fifo_check(const gcm_frun_ctx* c, u32 put, int budget);
void rsx_live_draw_fifo_check_end(const gcm_frun_ctx* c);

#ifdef __cplusplus
}
#endif
#endif /* PS3RECOMP_GCM_WALK_H */
