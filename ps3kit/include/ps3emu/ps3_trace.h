/* ps3_trace.h -- a frame timeline in memory (v00.95). Off by default: every hook is one load and a branch.
 * The lab's "trace <ms>" switches it on, waits, and writes the spans (trace.bin); scripts/ps5/trace-report.py lays
 * them out by frame: the SPURS runs per SPU, what the PPU main thread waited for, the walker's parks and the flips.
 * PS3_TRACE=0: the lab cannot switch it on. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { PS3_TR_RUN = 1,    /* a SPURS run: id = SPU, a = workload id | resident overlay << 8 */
       PS3_TR_SPIN = 2,   /* a PPU spin wait: id = site (ppu_spin_backoff) */
       PS3_TR_PARK = 3,   /* the walker standing on a park */
       PS3_TR_FLIP = 4,   /* a flip (no length) */
       PS3_TR_SYS = 5,    /* an lv2 call of the PPU main thread: a = its number */
       PS3_TR_HLE = 6,    /* a library call of the PPU main thread: a = its NID */
       PS3_TR_WWAIT = 7 };/* another wait of the walker: a = which */
extern volatile int g_ps3_tr_on;
extern uint32_t g_ps3_tr_main_tid;   /* the PPU main thread's guest id */
void ps3_tr_span(int kind, int id, uint32_t a, unsigned long long t0, unsigned long long t1);   /* ps3_qpc_us times */
void ps3_tr_turn(int kind, int id);      /* one turn of a polling loop: turns less than 100 us apart are one span */
void ps3_tr_set_ovl(int ovl);            /* the SPU code this thread's run had resident at its end */
int  ps3_tr_ovl(void);
int  ps3_tr_capture(int ms, const char* path, char* out, unsigned long size);   /* the lab */
/* v01.05, the job log (the lab's "joblog <ms>"): records of 32-bit words, each led by kind << 16 | words, its first two
 * after that the time in us. 1 = an EDGE job (edge_rgn.h), 2 = a report method of the walker, 3 = a draw of the walker,
 * 4 = a flip. Off: one load a hook. */
extern volatile int g_ps3_jl_on;
void ps3_jl_put(int kind, const uint32_t* w, uint32_t n);
int  ps3_jl_capture(int ms, const char* path, char* out, unsigned long size);
#ifdef __cplusplus
}
#endif
