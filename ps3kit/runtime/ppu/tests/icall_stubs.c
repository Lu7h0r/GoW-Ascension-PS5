/* What ppu_loader.cpp refers to besides, for test_ppu_icall_inline.cpp: words at rest, and functions that no call here
 * may reach. */
#include <stdint.h>
#include <stdlib.h>
_Thread_local uint32_t g_spu_ll_hint;
int g_spu_ll_stats, g_ps3_tr_on, g_spu_coh_fast, g_spu_coh_fast_late, g_spu_coh_locked, g_spu_coh_armed;
uint32_t g_ps3_tr_main_tid, g_wtrace_lo, g_wtrace_lo2, g_wtrace_span, g_wtrace_span2;
_Alignas(64) unsigned char g_occl_rdiag_line[256], g_spu_coh_bitmap[1 << 22];
unsigned long long ps3_qpc_us(void) { return 0; }
int spu_coh_live_on(void) { return 0; }
#define NO(f) void f(void) { abort(); }
NO(lv2_try_syscall) NO(ppu_prof_stamp) NO(ps3_mmapper_block_size) NO(ps3_msf) NO(ps3_tr_span) NO(spu_coh_notify_write_clear)
NO(spu_coh_store_fast) NO(spu_lockline_lock_ea) NO(spu_lockline_lock_range) NO(spu_lockline_unlock_ea)
NO(spu_lockline_unlock_range) NO(spu_wtrace_rec2)
