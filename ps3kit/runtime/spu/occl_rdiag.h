/*
 * ps3recomp - OCCL_RDIAG's hook (cellGcmSys.c sets it once, at the first main-memory report, and only with
 * OCCL_RDIAG=1): every SPU DMA and every out-of-line PPU load tests it. In a 64-byte line nothing else writes:
 * v99a had it beside the walker's report counter (g_gcm_vx_report_skips, one store per ZPASS report) and the walk
 * statistics, so each of those stores took the line from the SPU threads. The old name stays as a macro.
 */
#ifndef PS3RECOMP_OCCL_RDIAG_H
#define PS3RECOMP_OCCL_RDIAG_H
#include <stdint.h>
typedef void (*occl_rdiag_fn)(uint32_t ea, uint32_t n, int src, uint32_t who, uint32_t lsa);
typedef struct __attribute__((aligned(64))) occl_rdiag_line { occl_rdiag_fn volatile fn; char pad_[64 - sizeof(occl_rdiag_fn)]; } occl_rdiag_line;
typedef char occl_rdiag_line_is_one_line[sizeof(occl_rdiag_line) == 64 ? 1 : -1];
#ifdef __cplusplus
extern "C"
#else
extern
#endif
occl_rdiag_line g_occl_rdiag_line;   /* cellGcmSys.c */
#define g_occl_rdiag_fn (g_occl_rdiag_line.fn)
#endif /* PS3RECOMP_OCCL_RDIAG_H */
