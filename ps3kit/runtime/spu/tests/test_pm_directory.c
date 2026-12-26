/* test_pm_directory: the directory of policy-module contexts (spurs_policy.c: policy_slot, policy_slot_release,
 * spurs_policy_release_workload, spurs_policy_release_instance) under six runners and one retirer, with the lock
 * (SPURS_PM_FAST=0), without it, and with the switch flipped while they run. run_pm_directory.sh cuts the code out of
 * spurs_policy.c. Checked: a held slot is held by one, its context is never freed while held, the counts end at 0, nobody
 * hangs (alarm). Arguments: <mode 0 lock | 1 fast | 2 flipping> <ms> [<work>: loop turns inside a run] */
#include "win32_compat.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
typedef struct spu_context { volatile uint32_t magic, busy; } spu_context;
typedef void (*spu_lifted_entry_fn)(spu_context*);
static volatile long g_freed, g_made;
static void spu_coh_unregister(spu_context* c) { assert(c->magic == 0x600DC0DE); assert(!c->busy); c->magic = 0xDEADDEAD; __atomic_add_fetch(&g_freed, 1, __ATOMIC_RELAXED); }
static void spu_mfc_release(spu_context* c) { (void)c; }
#include "pm_directory_cut.inc"
static volatile int stop; static int work = 200;
static const uint32_t EA[3] = {0x1000, 0x2000, 0x3000};
static volatile long g_runs, g_null, g_busy_wkl, g_ok_wkl, g_inst;
static void* runner(void* p)
{
    const unsigned me = (unsigned)(uintptr_t)p; uint32_t r = 12345 + me * 7919; long n = 0, nul = 0;
    while (!__atomic_load_n(&stop, __ATOMIC_RELAXED)) {
        r = r * 1664525 + 1013904223;
        const uint32_t ea = EA[(r >> 8) % 3], wid = (r >> 12) % 8, lane = (r >> 20) % 7 ? me : (r >> 24) % 6;   /* mostly its own lane */
        struct PmInstance* o = NULL; struct PmSlot* s = policy_slot(ea, wid, lane, &o);
        if (!s) { nul++; continue; }
        assert(o && s == &o->slots[wid][lane] && o->ea == ea && o->used);
        if (!s->ctx) { spu_context* c = malloc(sizeof *c); c->magic = 0x600DC0DE; c->busy = 0; s->ctx = c; __atomic_add_fetch(&g_made, 1, __ATOMIC_RELAXED); }
        assert(s->ctx->magic == 0x600DC0DE);
        assert(__atomic_exchange_n(&s->ctx->busy, 1, __ATOMIC_ACQ_REL) == 0);
        for (volatile int k = 0; k < work; k++) {}
        assert(s->ctx->magic == 0x600DC0DE);
        __atomic_store_n(&s->ctx->busy, 0, __ATOMIC_RELEASE);
        policy_slot_release(s, o, wid); n++;
    }
    __atomic_add_fetch(&g_runs, n, __ATOMIC_RELAXED); __atomic_add_fetch(&g_null, nul, __ATOMIC_RELAXED); return 0;
}
static int flip;
static void* retirer(void* p)
{
    (void)p; uint32_t r = 99;
    while (!__atomic_load_n(&stop, __ATOMIC_RELAXED)) {
        r = r * 1664525 + 1013904223;
        if ((r >> 10) % 8) { if (spurs_policy_release_workload(EA[(r >> 16) % 3], (r >> 20) % 8)) g_busy_wkl++; else g_ok_wkl++; }
        else { spurs_policy_release_instance(EA[(r >> 16) % 3]); g_inst++; }
        if (flip) g_spurs_pm_fast = (r >> 28) & 1;
        usleep((r >> 5) % 60);
    }
    return 0;
}
int main(int c, char** v)
{
    const int mode = c > 1 ? atoi(v[1]) : 1, ms = c > 2 ? atoi(v[2]) : 1000; if (c > 3) work = atoi(v[3]);
    const int ret = !(c > 4 && atoi(v[4]) == 0);
    g_spurs_pm_fast = mode != 0; flip = mode == 2; alarm(ms / 1000 + 20);
    pthread_t t[7]; for (long i = 0; i < 6; i++) pthread_create(&t[i], 0, runner, (void*)i);
    if (ret) pthread_create(&t[6], 0, retirer, 0);
    usleep(ms * 1000); __atomic_store_n(&stop, 1, __ATOMIC_RELAXED); for (int i = 0; i < 6 + ret; i++) pthread_join(t[i], 0);
    for (int i = 0; i < SPURS_PM_INSTANCES; i++) { assert(!s_pm_instances[i].users && !s_pm_instances[i].retiring);
        for (int w = 0; w < SPURS_PM_MAX_WKL; w++) assert(!s_pm_instances[i].workload_users[w] && !s_pm_instances[i].closing[w]); }
    for (int i = 0; i < 3; i++) spurs_policy_release_instance(EA[i]);
    assert(g_made == g_freed);
    printf("mode %d: %ld runs (%.0f ns each a thread), %ld refused, workloads released %ld busy %ld, instances %ld, contexts made %ld freed %ld: ok\n",
           mode, g_runs, ms * 1e6 * 6 / (g_runs ? g_runs : 1), g_null, g_ok_wkl, g_busy_wkl, g_inst, g_made, g_freed);
    return 0;
}
