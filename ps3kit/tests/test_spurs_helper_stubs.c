/* What tests/test_spurs_helper.c needs from the rest of the title (a unit of its own: the title declares some of these with
 * other types than cellSpurs.c does). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/platform/win32_compat.h"
#include "../runtime/spu/occl_rdiag.h"
unsigned long long ps3_qpc_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (unsigned long long)t.tv_sec * 1000000ull + t.tv_nsec / 1000; }
void cellGcm_fifo_kick(void) {}
static volatile uint32_t s_pea; const volatile uint32_t* cellGcm_park_ea_ptr(void) { return &s_pea; }
void cellGcm_park_kick_flush(void) {}
void cellGcm_park_run_begin(void) {}
int cellGcm_refwait_line(char* b, int n) { if (n) b[0] = 0; return 0; }
volatile int g_edge6_on, g_ld_prio_on, g_ps3_tr_on, g_q4_snd_on;
const void* g_spu_iojrn_rt; __thread const void* t_spu_iojrn;
int host_cpu_hybrid(void) { return 0; }
int host_kernel_spin_auto(void) { return 0; }
int host_kernel_spin_auto_varies(void) { return 0; }
int host_pin_self_exclusive(void) { return 0; }
__attribute__((weak)) void host_pin_thread(int role, int i) { (void)role; (void)i; }
uint32_t ppu_hle_inject_base = 0x20000000;
int ps3_tr_ovl(void) { return 0; }
void ps3_tr_set_ovl(int o) { (void)o; }
__attribute__((weak)) void ps3_tr_span(int kind, int id, uint32_t a, unsigned long long t0, unsigned long long t1) { (void)kind; (void)id; (void)a; (void)t0; (void)t1; }
occl_rdiag_line g_occl_rdiag_line;
