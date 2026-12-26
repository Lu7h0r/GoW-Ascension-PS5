/* Symbols the PS5 build gets from other parts of the program (cellGcmSys.c, the HLE layer, the platform timer,
 * ascension's spu_fnrec.c), stubbed for the standalone runtime harnesses in this folder. */
#include <stdint.h>
#include <time.h>
#include "spu_context.h"
#include "spu_iojrn.h"

unsigned long long ps3_qpc_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000ull + (unsigned long long)ts.tv_nsec / 1000ull;
}
static uint32_t s_park_ea;
const volatile uint32_t* cellGcm_park_ea_ptr(void) { return &s_park_ea; }
void cellGcm_fifo_kick(void) {}
SPU_THREAD_LOCAL const struct spu_iojrn_ops* t_spu_iojrn;
const spu_iojrn_rt* g_spu_iojrn_rt;
int spurs_ready_level(void) { return 0; }
uint32_t spurs_poll_select(uint32_t ea, uint32_t cur, uint32_t spu) { (void)ea; (void)cur; (void)spu; return 0; }
uint32_t ppu_hle_inject_base = 0x20000000u;
#include "occl_rdiag.h"
occl_rdiag_line g_occl_rdiag_line;        /* cellGcmSys.c */
volatile int g_ps3_tr_on;              /* ps3_trace.c */
void ps3_tr_set_ovl(int ovl) { (void)ovl; }
