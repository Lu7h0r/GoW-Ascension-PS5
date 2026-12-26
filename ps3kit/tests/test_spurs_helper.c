/* The SPU helper, ZP_PROXY and ZP_LOCK_SPIN_US (libs/spurs/zp_helper.inc, zp_pool.inc) on a manufactured render graph:
 * four job lists (wids 9-12: 9 releases 10 and 11, 11 releases 12), a sound workload on SPU 5 only (wid 8, long runs) and
 * a low-priority one everywhere (wid 3), worked by a policy that claims, runs and polls as the job manager does. The main
 * thread waits for list 10, works, waits for list 12, works, as the title's does. No game code.
 *   test_spurs_helper <frames> <seed> <chaos 0|1|2>     (ZP_HELPER, ZP_PROXY, ZP_LOCK_SPIN_US from the environment)
 * chaos 1: pool threads are stopped for 0.2-1.5 ms at random places (a signal), as when another thread takes the processor;
 * 2: and the switches change all the time.
 * Checked: every job once a frame, and no list before its release; one run at most per workload and SPU, one of wids 9-14
 * on SPU 5 (a buffer per SPU number shows two); no job begun on the helper once the main thread went on; no lost frame.
 * Build (Linux, clang), in ps3kit: clang -std=gnu17 -O2 -w -msse4.1 -ffunction-sections -fdata-sections -Wl,--gc-sections
 *   -include runtime/platform/ps3_declspec.h -Iinclude -Iruntime/spu -Iruntime/platform tests/test_spurs_helper.c
 *   tests/test_spurs_helper_stubs.c runtime/spu/{spu_channels,spu_drain,spu_lockstep,spu_coherency,spu_workload,
 *   spurs_policy,spurs_job,spu_tsp_weak,spu_vm_pagemap,spurs_policy_blob_weak,spu_interp,spu_wtrace}.c
 *   runtime/platform/win32_compat.c -pthread -lm -o test_spurs_helper */
#include "../libs/spurs/cellSpurs.c"
#include <assert.h>
#include <signal.h>
#include <stdatomic.h>
#include <pthread.h>
void spu_indirect_branch(spu_context*);
uint8_t* vm_base;
uint32_t ppu_vm_size = 0x20000;
int g_resv_store_active;
uint32_t g_ww_lo, g_ww_hi, g_barrier_sync_watch, g_spu_image_src_ea, g_spu_image_ls_start, g_spu_image_span;
unsigned long long ps3_ms_now(void) { return ps3_qpc_us() / 1000; }
void ppu_resv_break_store(uint64_t ea) { (void)ea; }
void ps3_ww_report_inline(uint32_t a, uint64_t v, int w) { (void)a; (void)v; (void)w; }
void sys_event_queue_cancel_by_id(u32 id) { (void)id; }
void sys_event_queue_uncancel_by_id(u32 id) { (void)id; }

enum { EA = 0x1000, NJ = 512 };
#define FAIL(...) do { fprintf(stderr, "FAIL: " __VA_ARGS__); fprintf(stderr, "\n"); abort(); } while (0)
static struct { pthread_mutex_t m; int n, next, left; atomic_int ran[NJ]; int us; } g_l[16];
static atomic_int g_running[16][8], g_sp5, g_stop;
static int g_buf[8][64];
static atomic_llong g_jobs[2], g_late_begin, g_late_max, g_seen_helper_wid[16];
static unsigned g_seed;
static int g_chaos;
static unsigned rnd(unsigned* s) { *s = *s * 1103515245u + 12345u; return *s >> 16; }
static void busy(unsigned us) { const unsigned long long t = ps3_qpc_us(); while (ps3_qpc_us() - t < us) YieldProcessor(); }
static void set_ready(u32 w, u8 v)   /* an SPU atomic on the instance's first line */
{
    ef_head_begin(EA); vm_base[EA + wkl_ready_off(w)] = v; ef_head_end(EA);
    spurs_line_committed(EA);
}
static int claim(u32 w)
{
    pthread_mutex_lock(&g_l[w].m);
    const int j = g_l[w].next < g_l[w].n ? g_l[w].next++ : -1;
    pthread_mutex_unlock(&g_l[w].m);
    return j;
}
static void fill(u32 w, int n, int us)
{
    pthread_mutex_lock(&g_l[w].m);
    if (g_l[w].left) FAIL("list %u filled with %d jobs left", w, g_l[w].left);
    for (int i = 0; i < n; i++) atomic_store(&g_l[w].ran[i], 0);
    g_l[w].us = us; g_l[w].next = 0; g_l[w].left = n; g_l[w].n = n;
    pthread_mutex_unlock(&g_l[w].m);
}
static pthread_t g_pt[7];
static atomic_int g_pt_ok[7];
static void policy(spu_context* c)
{
    const u32 w = spu_ls_read32(c, 0x1DC), sp = spu_ls_read32(c, 0x1C8);
    unsigned seed = g_seed ^ (unsigned)(uintptr_t)c ^ (unsigned)ps3_qpc_us();
    if (sp > 5) FAIL("SPU number %u", sp);
    if (atomic_fetch_add(&g_running[w][sp], 1)) FAIL("two runs of workload %u on SPU %u", w, sp);
    const int rj5 = sp == 5 && w >= 9 && w <= 14;
    if (rj5 && atomic_fetch_add(&g_sp5, 1)) FAIL("two of wids 9-14 on SPU 5 (%u)", w);
    const int helper = s_zh.run == (LONG)(0x10000u | sp << 8 | w);
    if (helper && !atomic_load(&g_pt_ok[6])) { g_pt[6] = pthread_self(); atomic_store(&g_pt_ok[6], 1); }
    for (;;) {
        int j = claim(w);
        if (j < 0) {   /* nothing: the ready count to 0, a second look, the count back if that finds a job */
            ef_head_begin(EA); const u8 old = vm_base[EA + wkl_ready_off(w)]; vm_base[EA + wkl_ready_off(w)] = 0; ef_head_end(EA);
            j = claim(w);
            if (j >= 0) { ef_head_begin(EA); if (!vm_base[EA + wkl_ready_off(w)]) vm_base[EA + wkl_ready_off(w)] = old; ef_head_end(EA); spurs_line_committed(EA); }
            else break;
        }
        if (helper) {
            const unsigned long long now = ps3_qpc_us();
            if (!s_zh_main.beat && now - s_zh_main.end < 1000000) {
                const long long d = (long long)(now - s_zh_main.end);
                atomic_fetch_add(&g_late_begin, 1);
                if (d > atomic_load(&g_late_max)) atomic_store(&g_late_max, d);
            }
            atomic_fetch_add(&g_seen_helper_wid[w], 1);
        }
        if (atomic_fetch_add(&g_l[w].ran[j], 1)) FAIL("workload %u job %d twice", w, j);
        if (rj5 || w == 11) for (int i = 0; i < 64; i++) g_buf[sp][i] = (int)(w << 16 | (u32)j);
        busy((unsigned)g_l[w].us / 2 + rnd(&seed) % (unsigned)(g_l[w].us + 1));
        if (rj5 || w == 11) for (int i = 0; i < 64; i++) if (g_buf[sp][i] != (int)(w << 16 | (u32)j)) FAIL("SPU %u's buffer: %x, not %x", sp, g_buf[sp][i], w << 16 | j);
        pthread_mutex_lock(&g_l[w].m);
        const int left = --g_l[w].left;
        pthread_mutex_unlock(&g_l[w].m);
        atomic_fetch_add(&g_jobs[helper], 1);
        if (!left) {
            if (w == 9) { fill(10, 60 + (int)(rnd(&seed) % 60), 47); fill(11, 40, 60); set_ready(10, 8); set_ready(11, 8); }
            if (w == 11) { fill(12, 30, 60); set_ready(12, 8); }
        }
        c->pc = SPURS_PM_SELECT_WORKLOAD_LS; spu_indirect_branch(c);
        if (c->gpr[3]._u32[0] != w) break;
    }
    if (rj5) atomic_fetch_sub(&g_sp5, 1);
    atomic_fetch_sub(&g_running[w][sp], 1);
    c->pc = SPURS_PM_EXIT_TO_KERNEL_LS; spu_indirect_branch(c);
}
void host_pin_thread(enum host_role role, int i) { (void)role; if (i < 6) { g_pt[i] = pthread_self(); atomic_store(&g_pt_ok[i], 1); } }
static void on_usr1(int s) { (void)s; const struct timespec t = { 0, 200000 + (long)(ps3_qpc_us() * 7919 % 1300000) }; nanosleep(&t, NULL); }
static void* chaos(void* a)
{
    (void)a; unsigned s = g_seed * 7 + 1;
    while (!atomic_load(&g_stop)) {
        const struct timespec t = { 0, 300000 + (long)(rnd(&s) % 700) * 1000 }; nanosleep(&t, NULL);
        const unsigned k = rnd(&s) % 7;
        if (atomic_load(&g_pt_ok[k])) pthread_kill(g_pt[k], SIGUSR1);
        if (g_chaos == 2) switch (rnd(&s) % 16) {   /* the lab's switches, live */
            case 0: g_zp_helper = (int)(rnd(&s) % 4); break;
            case 1: g_zp_proxy = (int)(rnd(&s) % 2); break;
            case 2: g_zp_lock_spin = rnd(&s) % 2 ? 20 : 0; break;
        }
    }
    return NULL;
}
static void* feeder(void* a)   /* the sound's block every 5.3 ms, the streaming's jobs now and then */
{
    (void)a; unsigned s = g_seed * 3 + 5;
    while (!atomic_load(&g_stop)) {
        if (!g_l[8].left) { fill(8, 5, 700); cellSpursReadyCountStore((CellSpurs*)EA, 8, 1); }
        if (!g_l[3].left && rnd(&s) % 3 == 0) { fill(3, 10, 40); cellSpursReadyCountStore((CellSpurs*)EA, 3, 5); }
        const struct timespec t = { 0, 1000000 }; nanosleep(&t, NULL);
    }
    return NULL;
}
static unsigned long long wait_list(u32 w, int site)
{
    const unsigned long long t0 = ps3_qpc_us();
    (void)site;
    for (;;) {
        const unsigned long long now = ps3_qpc_us();
        zp_helper_turn(now);
        for (int i = 0; i < 2; i++) YieldProcessor();
        if (g_l[w].n && !__atomic_load_n(&g_l[w].left, __ATOMIC_ACQUIRE)) break;
        if (now - t0 > 3000000) {
            for (int i = 8; i < 13; i++) fprintf(stderr, "  wid %d: left %d next %d of %d ready %d active %d\n", i, g_l[i].left, g_l[i].next, g_l[i].n, vm_base[EA + wkl_ready_off(i)], s_inst[0].active[i]);
            FAIL("workload %u's list stands still", w);
        }
    }
    zp_helper_done();
    return ps3_qpc_us() - t0;
}
int main(int argc, char** argv)
{
    const int frames = argc > 1 ? atoi(argv[1]) : 200, ch = argc > 3 ? atoi(argv[3]) : 0;
    g_chaos = ch;
    g_seed = argc > 2 ? (unsigned)atoi(argv[2]) : 1;
    setenv("SPURS_READY_LEVEL", "1", 0); setenv("SPURS_PRIO_SCHED", "1", 0); setenv("SPURS_KICK_FIRST", "1", 0);
    setenv("SPURS_IDLE_BACKOFF_MAX", "2", 0); setenv("ZP_THREADS", "6", 0); setenv("ZP_MUX", "1", 0); setenv("ZP_POOL", "1", 0);
    vm_base = calloc(1, ppu_vm_size + 4096);
    for (int i = 0; i < 16; i++) pthread_mutex_init(&g_l[i].m, NULL);
    memset(vm_base + 0x9000, 0x5A, 16);
    spu_workload_register_img(spu_workload_fingerprint(vm_base + 0x9000, 16), policy, 77, "manufactured job manager");
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = on_usr1; sa.sa_flags = SA_RESTART; sigaction(SIGUSR1, &sa, NULL);
    assert(cellSpursInitialize((CellSpurs*)EA, 6, 0, 0, 0) == 0);
    static const u8 row_all[8] = { 13, 13, 13, 12, 11, 11, 0, 0 }, row_rj[8] = { 8, 8, 8, 8, 8, 8, 0, 0 }, row_snd[8] = { 0, 0, 0, 0, 0, 1, 0, 0 };
    for (u32 w = 0; w <= 12; w++) {
        memcpy(vm_base + 0x8020, w == 8 ? row_snd : w >= 9 ? row_rj : row_all, 8);
        assert(cellSpursAddWorkload((CellSpurs*)EA, (u32*)0x8000, (void*)0x9000, 16, 0, (u8*)0x8020, 1, w == 8 ? 1 : 8) == 0);
        assert(vm_read32(0x8000) == w);
    }
    const int allowed = zp_helper_allow(1);
    s_zs_next = ~0ull >> 1;   /* the 5 s lines would take the counters */
    pthread_t f, c;
    pthread_create(&f, NULL, feeder, NULL);
    if (ch) pthread_create(&c, NULL, chaos, NULL);
    unsigned long long chain = 0, waited = 0; int waits = 0; unsigned s = g_seed;
    for (int k = 0; k < frames; k++) {
        const unsigned long long t0 = ps3_qpc_us();
        for (int i = 10; i <= 12; i++) g_l[i].n = 0;
        fill(9, 80 + (int)(rnd(&s) % 40), 80);
        cellSpursReadyCountStore((CellSpurs*)EA, 9, 8);
        busy(300);
        unsigned long long w1 = wait_list(10, 4);
        busy(570);
        unsigned long long w2 = wait_list(12, 5);
        waits += (w1 > 30) + (w2 > 30); waited += w1 + w2;
        chain += ps3_qpc_us() - t0;
        for (int w = 9; w <= 12; w++) for (int i = 0; i < g_l[w].n; i++) if (atomic_load(&g_l[w].ran[i]) != 1) FAIL("frame %d: workload %d job %d ran %d times", k, w, i, g_l[w].ran[i]);
        if (rnd(&s) % 64 == 0) {   /* the placement governor's change of mode */
            if (!zp_helper_allow(0)) FAIL("the helper does not end");
            if (s_zh.run || s_zh.shadow) FAIL("the helper runs, not allowed");
            busy(100); zp_helper_allow(1);
        }
        busy(rnd(&s) % 1500);
    }
    atomic_store(&g_stop, 1);
    pthread_join(f, NULL); if (ch) pthread_join(c, NULL);
    for (int i = 0; i < 3000 && (g_l[8].left || g_l[3].left); i++) busy(1000);
    if (g_l[8].left || g_l[3].left) FAIL("sound or streaming jobs left: %d, %d", g_l[8].left, g_l[3].left);
    printf("frames %d chain %.0f us, %d waits %.0f us a frame; jobs pool %lld helper %lld (wid 9 %lld, 10 %lld, 11 %lld, 12 %lld); allowed %d; windows %lld; late lanes %lld runs %lld us, beside the sound %lld runs %lld us; "
           "begun after the end %lld (max %lld us); tail %lld, max %lld us; lock waits %lld (>50 us %lld, max %lld); proxies %lld; late starts %lld (%lld us)\n",
           frames, (double)chain / frames, waits, (double)waited / frames, g_jobs[0], g_jobs[1], g_seen_helper_wid[9], g_seen_helper_wid[10], g_seen_helper_wid[11], g_seen_helper_wid[12],
           allowed, s_zh_win, s_zh_runs[0], s_zh_us[0], s_zh_runs[1], s_zh_us[1], g_late_begin, g_late_max, s_zh_tail_n, s_zh_tail_max, s_zl_kn, s_zl_k50, s_zl_kmax, s_zl_px, s_zl_n, s_zl_us);
    return 0;
}
