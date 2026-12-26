/* SPURS_POLL_KICK (libs/spurs/poll_kick.inc) and an earlier kick of a job stream (GOWA_JSTREAM_KICK), on the real pool with
 * a manufactured policy that keeps the Wws job manager's habits: it claims, runs, and asks the kernel only once its timer
 * (LS 0x15A0, the interval by SPU at LS 0x15B0) has run out; with nothing left it swaps its ready count to 0, looks again
 * and puts it back if that finds a job. Workloads: three geometry lists (wids 15-17, SPUs 0-3), a general one (13), sound
 * on SPU 5 (8), and the stream (3): the main thread pushes jobs through a ring of four buffers of 14 and calls SPUs as the
 * title does, waits when the ring is full and at the end. No game code.
 *   test_spurs_poll_kick <walks> <seed> <threshold, 13 the title's> <us between pushes> <jobs a walk> <pollkick 0|1|2>
 *   (2: the switch and the threshold change all the time: only the checks count)
 * Checked: every job of every list exactly once, no walk that stands still, one run at most per workload and SPU.
 * Printed: how long the main thread stood in the ring and at the end, what the other lists got done meanwhile.
 * Build (Linux, clang), in ps3kit: tests/test_spurs_helper.c's line with this file in its place. */
#include "../libs/spurs/cellSpurs.c"
#include <assert.h>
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
void host_pin_thread(enum host_role role, int i) { (void)role; (void)i; }

enum { EA = 0x1000, NJ = 512, RING = 4, BUF = 14 };
#define FAIL(...) do { fprintf(stderr, "FAIL: " __VA_ARGS__); fprintf(stderr, "\n"); abort(); } while (0)
static struct { pthread_mutex_t m; int n, next, left; atomic_int ran[NJ]; int us; atomic_llong total; } g_l[32];
static atomic_int g_running[32][8], g_stop;
/* the stream: jobs pushed, claimed, done; first unread buffer */
static struct { pthread_mutex_t m; atomic_uint pushed, claimed, done, rbuf; atomic_int ran[NJ], left[RING]; int us; } g_s;
static atomic_llong g_polls, g_lat_n, g_lat_us;
static unsigned rnd(unsigned* s) { *s = *s * 1103515245u + 12345u; return *s >> 16; }
static void busy(double us) { const unsigned long long t = ps3__mono_ns(), d = (unsigned long long)(us * 1000); while (ps3__mono_ns() - t < d) YieldProcessor(); }
static void set_ready(u32 w, u8 v, int only_from_0)
{
    ef_head_begin(EA);
    if (!only_from_0 || !vm_base[EA + wkl_ready_off(w)]) vm_base[EA + wkl_ready_off(w)] = v;
    ef_head_end(EA);
    spurs_line_committed(EA);
}
static int claim(u32 w)
{
    int j = -1;
    if (w == 3) {
        unsigned c = atomic_load(&g_s.claimed);
        while (c < atomic_load(&g_s.pushed)) if (atomic_compare_exchange_weak(&g_s.claimed, &c, c + 1)) return (int)c;
        return -1;
    }
    pthread_mutex_lock(&g_l[w].m);
    if (g_l[w].next < g_l[w].n) j = g_l[w].next++;
    pthread_mutex_unlock(&g_l[w].m);
    return j;
}
static void finish(u32 w, int j)
{
    if (w == 3) {
        if (atomic_fetch_add(&g_s.ran[j % NJ], 1)) FAIL("stream job %d twice", j);
        pthread_mutex_lock(&g_s.m);   /* the end of the job: its buffer's count, and the read buffer past the empty ones */
        atomic_fetch_add(&g_s.left[j / BUF % RING], -1);
        atomic_fetch_add(&g_s.done, 1);
        while (atomic_load(&g_s.pushed) >= (atomic_load(&g_s.rbuf) + 1) * BUF && !atomic_load(&g_s.left[atomic_load(&g_s.rbuf) % RING])) {
            atomic_store(&g_s.left[atomic_load(&g_s.rbuf) % RING], BUF); atomic_fetch_add(&g_s.rbuf, 1); }
        pthread_mutex_unlock(&g_s.m);
        return;
    }
    if (atomic_fetch_add(&g_l[w].ran[j], 1)) FAIL("workload %u job %d twice", w, j);
    pthread_mutex_lock(&g_l[w].m); g_l[w].left--; pthread_mutex_unlock(&g_l[w].m);
    atomic_fetch_add(&g_l[w].total, 1);
}
static void fill(u32 w, int n, int us)
{
    pthread_mutex_lock(&g_l[w].m);
    if (g_l[w].left) FAIL("list %u filled with %d jobs left", w, g_l[w].left);
    for (int i = 0; i < n; i++) atomic_store(&g_l[w].ran[i], 0);
    g_l[w].us = us; g_l[w].next = 0; g_l[w].left = n; g_l[w].n = n;
    pthread_mutex_unlock(&g_l[w].m);
}
static void policy(spu_context* c)
{
    static const u16 gap[8] = { 0x3030, 0x3030, 0x3030, 0x3030, 0x300C, 0x0C00, 0x0C00, 0x0C00 };
    const u32 w = spu_ls_read32(c, 0x1DC), sp = spu_ls_read32(c, 0x1C8);
    unsigned seed = (unsigned)(uintptr_t)c ^ (unsigned)ps3_qpc_us();
    if (sp > 5) FAIL("SPU number %u", sp);
    if (atomic_fetch_add(&g_running[w][sp], 1)) FAIL("two runs of workload %u on SPU %u", w, sp);
    busy(6);   /* the module's start: its code and tables */
    spu_ls_write32(c, 0x15A0, 0);
    for (;;) {
        int j = claim(w);
        if (j < 0) {
            ef_head_begin(EA); const u8 old = vm_base[EA + wkl_ready_off(w)]; vm_base[EA + wkl_ready_off(w)] = 0; ef_head_end(EA);
            j = claim(w);
            if (j < 0) break;
            set_ready(w, old, 1);
        }
        const int us = w == 3 ? g_s.us : g_l[w].us;
        busy(us / 2 + rnd(&seed) % (unsigned)(us + 1));
        finish(w, j);
        spurs_poll_soon(c->ls);   /* the hooked line of LS 0x2DE0, then what stands there */
        const u32 dec = (u32)-(s64)(ps3__mono_ns() * 798 / 10000), dl = spu_ls_read32(c, 0x15A0);
        if (dl && (s32)(dec - dl) > 0) continue;
        spu_ls_write32(c, 0x15A0, dec - gap[sp]);
        atomic_fetch_add(&g_polls, 1);
        c->pc = SPURS_PM_SELECT_WORKLOAD_LS; spu_indirect_branch(c);
        if (c->gpr[3]._u32[0] != w) break;
    }
    atomic_fetch_sub(&g_running[w][sp], 1);
    c->pc = SPURS_PM_EXIT_TO_KERNEL_LS; spu_indirect_branch(c);
}
static void* feeder(void* a)
{
    unsigned s = *(unsigned*)a * 3 + 5, tick = 0;
    while (!atomic_load(&g_stop)) {
        if (!g_l[8].left && tick % 5 == 0) { fill(8, 5, 500); cellSpursReadyCountStore((CellSpurs*)EA, 8, 1); }
        for (u32 w = 15; w <= 17; w++)
            if (!g_l[w].left && rnd(&s) % 4) { fill(w, 60 + (int)(rnd(&s) % 100), 35); cellSpursReadyCountStore((CellSpurs*)EA, w, 4); }
        if (!g_l[13].left && rnd(&s) % 3 == 0) { fill(13, 20 + (int)(rnd(&s) % 40), 60); cellSpursReadyCountStore((CellSpurs*)EA, 13, 4); }
        const struct timespec t = { 0, 400000 }; nanosleep(&t, NULL); tick++;
    }
    return NULL;
}
static int g_thr; static long long g_kicks;
static void kick(void)   /* func_004649B0 */
{
    const unsigned pend = atomic_load(&g_s.pushed) - atomic_load(&g_s.done);
    unsigned v = pend + atomic_load(&g_s.pushed) / BUF - atomic_load(&g_s.rbuf);
    if (v > 6) v = 6;
    cellSpursReadyCountStore((CellSpurs*)EA, 3, v); g_kicks++;
}
static unsigned long long stand(int full)
{
    const unsigned long long t0 = ps3__mono_ns(); kick();
    for (;;) {
        const unsigned p = atomic_load(&g_s.pushed);
        if (full ? p < (atomic_load(&g_s.rbuf) + RING) * BUF : atomic_load(&g_s.done) == p) break;
        YieldProcessor();
        if (ps3__mono_ns() - t0 > 3000000000ull) FAIL("the stream stands still: pushed %u claimed %u done %u ready %d active %d", p, atomic_load(&g_s.claimed),
            atomic_load(&g_s.done), vm_base[EA + wkl_ready_off(3)], s_inst[0].active[3]);
    }
    return ps3__mono_ns() - t0;
}
int main(int argc, char** argv)
{
    if (argc < 7) return 2;
    const int walks = atoi(argv[1]), d = atoi(argv[4]), nj = atoi(argv[5]), pk = atoi(argv[6]);
    unsigned seed = (unsigned)atoi(argv[2]), s = seed * 77 + 3; g_thr = atoi(argv[3]);
    setenv("SPURS_READY_LEVEL", "1", 0); setenv("SPURS_PRIO_SCHED", "1", 0); setenv("SPURS_KICK_FIRST", "1", 0);
    setenv("SPURS_IDLE_BACKOFF_MAX", "2", 0); setenv("ZP_THREADS", "6", 0); setenv("ZP_MUX", "1", 0); setenv("ZP_POOL", "1", 0);
    g_spurs_poll_kick = pk != 0;
    vm_base = calloc(1, ppu_vm_size + 4096);
    for (int i = 0; i < 32; i++) pthread_mutex_init(&g_l[i].m, NULL);
    pthread_mutex_init(&g_s.m, NULL); g_s.us = 110; for (int i = 0; i < RING; i++) atomic_store(&g_s.left[i], BUF);
    memset(vm_base + 0x9000, 0x5A, 16);
    spu_workload_register_img(spu_workload_fingerprint(vm_base + 0x9000, 16), policy, 77, "manufactured job manager");
    assert(cellSpursInitialize((CellSpurs*)EA, 6, 0, 0, 0) == 0);
    static const u8 row_all[8] = { 8, 8, 8, 8, 8, 8, 0, 0 }, row_edge[8] = { 6, 6, 6, 6, 0, 0, 0, 0 }, row_snd[8] = { 0, 0, 0, 0, 0, 1, 0, 0 };
    for (u32 w = 0; w <= 15; w++) {
        memcpy(vm_base + 0x8020, w == 8 ? row_snd : w == 15 ? row_edge : row_all, 8);
        assert(cellSpursAddWorkload((CellSpurs*)EA, (u32*)0x8000, (void*)0x9000, 16, 0, (u8*)0x8020, 1, w == 8 ? 1 : w == 15 ? 4 : 6) == 0);
        assert(vm_read32(0x8000) == w);
    }
    g_l[16].left = g_l[17].left = 1;   /* a CellSpurs of the first kind has 16 workloads: one geometry list, with three's jobs */
    pthread_t f; pthread_create(&f, NULL, feeder, &seed);
    unsigned long long ring = 0, end = 0, t_all = ps3__mono_ns(); int nring = 0; unsigned stream = 0; long long e0 = 0;
    for (int k = 0; k < walks; k++) {
        const int n = nj / 2 + (int)(rnd(&s) % (unsigned)(nj + 1));
        for (int i = 0; i < n; i++) {
            busy(d / 2.0 + rnd(&s) % (unsigned)(d + 1));
            if (pk == 2 && rnd(&s) % 8 == 0) { g_spurs_poll_kick = (int)(rnd(&s) & 1); g_thr = 1 + (int)(rnd(&s) % 14); }
            if (atomic_load(&g_s.pushed) >= (atomic_load(&g_s.rbuf) + RING) * BUF) { ring += stand(1); nring++; }
            const unsigned p = atomic_load(&g_s.pushed);
            if (p >= NJ / 2) { const int o = atomic_exchange(&g_s.ran[(p - NJ / 2) % NJ], 0); if (o != 1) FAIL("stream job %u ran %d times", p - NJ / 2, o); }
            atomic_store(&g_s.pushed, p + 1); stream++;
            const unsigned pend = p + 1 - atomic_load(&g_s.done), fr = (atomic_load(&g_s.rbuf) + RING) * BUF - (p + 1);
            if (pend >= (unsigned)g_thr || fr < 13) kick();
        }
        end += stand(0);
        busy(500 + rnd(&s) % 3000);
    }
    t_all = ps3__mono_ns() - t_all;
    e0 = atomic_load(&g_l[15].total) * 35 + atomic_load(&g_l[13].total) * 60;
    atomic_store(&g_stop, 1); pthread_join(f, NULL);
    for (int i = 0; i < 3000 && (g_l[8].left || g_l[13].left || g_l[15].left); i++) busy(1000);
    for (u32 w = 8; w <= 15; w++) { if (g_l[w].left) FAIL("%d jobs of workload %u left", g_l[w].left, w);
        for (int i = 0; i < g_l[w].n; i++) if (atomic_load(&g_l[w].ran[i]) != 1) FAIL("workload %u job %d ran %d times", w, i, atomic_load(&g_l[w].ran[i])); }
    long long m, t; spurs_poll_kick_counts(&m, &t);
    printf("kick at %2d, pollkick %d, %2d us a push, ~%d jobs: a walk: ring full %.2f times %4.0f us, end %4.0f us, stood %4.0f us; kicks %.1f, marks %.2f, taken %.2f; the other lists' SPU time %.2f of 6; %u stream jobs, %lld others\n",
           g_thr, pk, d, nj, (double)nring / walks, ring / 1e3 / walks, end / 1e3 / walks, (ring + end) / 1e3 / walks, (double)g_kicks / walks,
           (double)m / walks, (double)t / walks, e0 * 1e3 / (double)t_all, stream, (long long)(g_l[8].total + g_l[13].total + g_l[15].total));
    return 0;
}
