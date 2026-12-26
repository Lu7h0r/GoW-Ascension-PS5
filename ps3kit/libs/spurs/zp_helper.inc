/* The SPU helper (v0100): a seventh host thread for the pool. The PPU main thread has a processor core of its own (the
 * other half idles: gowa_ps4.cpp, place_mode "room"), and it stands still twice a frame, waiting for the render graph's
 * jobs (ppu_spin_backoff sites 4 and 5: ~4.4 of ~20.6 ms in God of War: Ascension's fights). Only then this thread runs
 * SPURS work on that other half. It is no seventh SPU: the job manager keeps six progress rows a list and RenJob11's jobs
 * write a buffer per SPU number, so a number above 5 has no place. What it runs:
 *   1  a lane that is filled and whose host thread does not come (off its processor, or stuck on si->lock): after
 *      ZP_HELPER_GRACE_US it takes the lane over; the late thread finds nothing and goes on.
 *   2  a second run on SPU 5 while that one runs the sound (wid 8, 3.5-8 ms a run, which keeps SPU 5 from the render
 *      graph in most frames): one of the workloads ZP_HELPER_WIDS (9-12), admitted by the kernel's rules for SPU 5.
 *      While it runs (s_zh.shadow), SPU 5's own slot takes none of wids 9-14: every (workload, SPU) pair has one run
 *      at most, as on the PS3; should SPU 5 fall idle, the helper hands over at its next job boundary.
 * The end: ppu_spin_done() (after the wait's loop) closes the window before the main thread goes on; the next poll of the
 * helper's run is answered "nothing" (spurs_poll_select), and it takes no job after that. The game's job manager polls
 * only when its timer has run out (LS 0x15A0: ~155 us on SPUs 0-4, ~38 on SPU 5), so for the helper's runs the timer is
 * cleared with every answer (SPURS_POLL_SOON, spu_channels.c): it asks before every job. What it has taken by then (the
 * job it runs, the one it loads) still runs beside the main thread. The main thread's heartbeat, every turn of its loop, is the second guard: ZH_BEAT_US without one, and the window is shut.
 * ZP_HELPER=0, the default (v01.00: no gain measured in the fights): off (no window opens); 1, 2: only that kind; 3 both. Live: the lab's "sw zphelp". Runs only after
 * zp_helper_allow(1), which gowa_ps4.cpp calls once the thread has its processor. */
#define ZH_HOST 99   /* claimed[]: the helper */
static struct { HANDLE ev, thread; unsigned grace_us; u32 wids; } s_zhc = { NULL, NULL, 10, 0x1E00 };
static volatile LONG s_zh_busy, s_zh_asleep;   /* asleep: 1 asleep (or about to), 2 woken */
static volatile long long s_zh_win, s_zh_runs[2], s_zh_us[2], s_zh_jobs, s_zh_tail_us, s_zh_tail_n, s_zh_tail_max, s_zh_open_us;

static void zh_max(volatile long long* m, long long v)
{
    long long o = __atomic_load_n(m, __ATOMIC_RELAXED);
    while (v > o && !__atomic_compare_exchange_n(m, &o, v, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
}

/* --- the PPU main thread's side: its own processor, no lock but the event's --- */
volatile int g_zp_helper_pause = 8;   /* pauses a turn while the helper runs: this core's other half gets the units */
void zp_helper_turn(unsigned long long now)
{
    static unsigned long long begin;
    if (!s_zh_main.allow || !g_zp_helper) return;
    if (!s_zh_main.beat) begin = now;
    __atomic_store_n(&s_zh_main.beat, now, __ATOMIC_RELEASE);
    if (now - begin >= 5 && __atomic_load_n(&s_zh_asleep, __ATOMIC_RELAXED) == 1) {   /* (a wait of a few us: not worth a wake) */
        LONG one = 1;
        if (__atomic_compare_exchange_n(&s_zh_asleep, &one, 2, 0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) SetEvent(s_zhc.ev);
    }
    if (__atomic_load_n(&s_zh.run, __ATOMIC_RELAXED)) for (int i = g_zp_helper_pause; i > 0; i--) YieldProcessor();
}
void zp_helper_done(void)
{
    if (!s_zh_main.beat) return;
    s_zh_main.end = ps3_qpc_us();
    __atomic_store_n(&s_zh_main.beat, 0, __ATOMIC_SEQ_CST);
}
/* on: windows open from now on (0: there is no helper). off: none does, and the helper is done with its run: 1, or 0
 * when that took more than 5 ms (the caller moves it off the processor). Any thread's. */
int zp_helper_allow(int on)
{
    if (on) { const int is = s_zhc.thread != NULL; __atomic_store_n(&s_zh_main.allow, is, __ATOMIC_SEQ_CST); return is; }
    __atomic_store_n(&s_zh_main.allow, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_zh_main.beat, 0, __ATOMIC_SEQ_CST);
    for (const unsigned long long t0 = ps3_qpc_us(); __atomic_load_n(&s_zh_busy, __ATOMIC_SEQ_CST);) {
        if (ps3_qpc_us() - t0 > 5000) return 0;
        YieldProcessor();
    }
    return 1;
}

/* --- the helper --- */
/* Could SPU 5 take workload w as well? spurs_admit's rules for a kicked workload (racy without the locks: a look). */
static int zh_wants(struct SpursInst* si, u32 ea, u32 enabled, u32 w)
{
    return (enabled & (0x80000000u >> w)) && vm_read8(ea + wkl_state_off(w)) == 2 && s_workloads[w].in_use &&
           s_workloads[w].spurs_ea == ea && !(g_spurs_wid_block & (1u << w)) &&
           (wkl_ready(ea, w) > si->active[w] || wkl_signalled(ea, w)) && wkl_prio(ea, w, 5) && si->active[w] < wkl_maxcont(ea, w);
}
static int zh_shadow_wid(struct SpursInst* si, ZpInst* z)
{
    const struct SpursPmSlot* s5 = &si->slots[5];
    if (si->nspus != 6 || !s5->busy || s5->wid != 8 || z->claimed[5] < 0 || z->fin[5] || !spurs_ready_level()) return -1;
    const u32 ea = si->ea, enabled = vm_read32(ea + SPURS_WKL_ENABLED);
    for (u32 w = 9; w <= 12; w++)   /* in the graph's order: 9 first */
        if ((s_zhc.wids >> w & 1) && zh_wants(si, ea, enabled, w)) return (int)w;
    return -1;
}
static struct SpursPmSlot s_zh_slot;   /* the second run on SPU 5 */

static void zh_window(struct SpursInst* si, ZpInst* z)
{
    unsigned long long since[6] = { 0 }, rest = 0;
    while (zh_open()) {
        const int on = g_zp_helper;
        const unsigned long long now = ps3_qpc_us();
        int lane = -1, sw = -1;
        if (on & 1)
            for (int sn = 0; sn < 6 && sn < (int)si->nspus; sn++) {
                const int late = __atomic_load_n(&si->slots[sn].busy, __ATOMIC_RELAXED) &&
                                 (z->fin[sn] || (__atomic_load_n(&z->claimed[sn], __ATOMIC_RELAXED) < 0 && (s_zhc.wids >> (si->slots[sn].wid & 31) & 1)));
                if (!late) since[sn] = 0;
                else if (!since[sn]) since[sn] = now;
                else if (now - since[sn] >= s_zhc.grace_us) lane = sn;
            }
        if (lane < 0 && (on & 2) && now >= rest) sw = zh_shadow_wid(si, z);
        if (lane < 0 && sw < 0) { for (int i = 0; i < 40; i++) YieldProcessor(); continue; }   /* ~1.5-3 us */
        struct SpursPmSlot* slot = NULL;
        zp_lock(si);
        if (!si->kernel_live || si->stopping || !zh_open()) { ReleaseSRWLockExclusive(&si->lock); continue; }
        if (lane >= 0) {
            since[lane] = 0;
            if (z->fin[lane]) zp_pass(si, ZPW_END);   /* its thread is stuck behind this lock: retired and filled again */
            if (si->slots[lane].busy && z->claimed[lane] < 0 && (s_zhc.wids >> (si->slots[lane].wid & 31) & 1)) {
                slot = &si->slots[lane];
                z->claimed[lane] = ZH_HOST;
                zp_note_start(z, slot);
            }
        } else if ((sw = zh_shadow_wid(si, z)) >= 0) {
            AcquireSRWLockExclusive(&s_workload_registry_lock);
            WklPm* pm = spurs_resolve_pm((u32)sw);
            if (pm) {
                slot = &s_zh_slot;
                slot->instance = si; slot->spu_num = 5; slot->trace_id = 6; slot->free_us = 0;
                si->idle[sw] = 0;
                spurs_slot_fill(si, slot, si->ea, (u32)sw, pm, 1 /* no wake */);
                __atomic_store_n(&s_zh.shadow, 1 + sw, __ATOMIC_SEQ_CST);
            }
            ReleaseSRWLockExclusive(&s_workload_registry_lock);
        }
        if (slot) __atomic_store_n(&s_zh.run, (LONG)(0x10000u | slot->spu_num << 8 | slot->wid), __ATOMIC_SEQ_CST);
        ReleaseSRWLockExclusive(&si->lock);
        if (!slot) continue;
        const int second = slot == &s_zh_slot;
        const unsigned long long t0 = ps3_qpc_us();
        const unsigned polls = zp_run_body(slot);
        const unsigned long long t1 = ps3_qpc_us(), end = s_zh_main.end;
        __atomic_add_fetch(&s_zh_runs[second], 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&s_zh_us[second], (long long)(t1 - t0), __ATOMIC_RELAXED);
        __atomic_add_fetch(&s_zh_jobs, polls, __ATOMIC_RELAXED);
        if (end > t0 && end < t1) {   /* the main thread went on during it: how long it had this run beside it */
            __atomic_add_fetch(&s_zh_tail_n, 1, __ATOMIC_RELAXED);
            __atomic_add_fetch(&s_zh_tail_us, (long long)(t1 - end), __ATOMIC_RELAXED);
            zh_max(&s_zh_tail_max, (long long)(t1 - end));
        }
        if (!polls) rest = t1 + 15;   /* its list had nothing to claim: not again at once */
        zp_lock(si);
        __atomic_store_n(&s_zh.run, 0, __ATOMIC_SEQ_CST);
        if (second) __atomic_store_n(&s_zh.shadow, 0, __ATOMIC_SEQ_CST);
        else z->claimed[lane] = -1;
        spurs_slot_retire(si, slot, polls);
        zp_pass(si, ZPW_END);   /* (t_zp_take_one 0: the pool's threads are woken for what it fills) */
        ReleaseSRWLockExclusive(&si->lock);
    }
}

static DWORD WINAPI zh_thread(LPVOID p)
{
    (void)p;
    ps3_host_thread_name("SPU helper");
    for (;;) {
        __atomic_store_n(&s_zh_asleep, 1, __ATOMIC_SEQ_CST);
        if (!zh_open()) WaitForSingleObject(s_zhc.ev, INFINITE);
        __atomic_store_n(&s_zh_asleep, 0, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s_zh_busy, 1, __ATOMIC_SEQ_CST);
        if (zh_open()) {   /* (busy before the look: zp_helper_allow(0) shuts the window, then waits for busy = 0) */
            const unsigned long long t0 = ps3_qpc_us();
            __atomic_add_fetch(&s_zh_win, 1, __ATOMIC_RELAXED);
            zh_window(&s_inst[0], &s_zp[0]);
            __atomic_add_fetch(&s_zh_open_us, (long long)(ps3_qpc_us() - t0), __ATOMIC_RELAXED);
        }
        __atomic_store_n(&s_zh_busy, 0, __ATOMIC_SEQ_CST);
    }
    return 0;
}

/* zp_start: once, for the title's first instance with six SPUs on a shared-lane pool. It sleeps until a window opens. */
static void zh_create(struct SpursInst* si, ZpInst* z)
{
    if (s_zhc.thread || si != &s_inst[0] || !z->mux || si->nspus != 6) return;
    const char* e = getenv("ZP_HELPER_GRACE_US"); if (e && *e) s_zhc.grace_us = (unsigned)atoi(e);
    e = getenv("ZP_HELPER_WIDS"); if (e && *e) s_zhc.wids = (u32)strtoul(e, NULL, 16) & 0x1E00u;
    e = getenv("ZP_HELPER_PAUSE"); if (e && *e) g_zp_helper_pause = atoi(e);
    s_zhc.ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (!s_zhc.ev) return;
    s_zhc.thread = CreateThread(NULL, 1u << 20, zh_thread, NULL, 0, NULL);
    fprintf(stderr, "[zp] helper thread %s: mode %d, workloads 0x%X, grace %u us\n", s_zhc.thread ? "made" : "could not be made",
            g_zp_helper, s_zhc.wids, s_zhc.grace_us);
}

/* the [zph] line, with the [zp] line (every 5 s, si->lock held) */
static void zh_stats_print(void)
{
    #define T(v) __atomic_exchange_n(&(v), 0, __ATOMIC_RELAXED)
    const long long w = T(s_zh_win), wu = T(s_zh_open_us), r0 = T(s_zh_runs[0]), u0 = T(s_zh_us[0]), r1 = T(s_zh_runs[1]), u1 = T(s_zh_us[1]);
    const long long j = T(s_zh_jobs), tn = T(s_zh_tail_n), tu = T(s_zh_tail_us), tm = T(s_zh_tail_max);
    const long long ln = T(s_zl_n), lu = T(s_zl_us), lr = T(s_zl_rn), lru = T(s_zl_rus), wn = T(s_zl_wn), wus = T(s_zl_wus), wm = T(s_zl_wmax);
    const long long kn = T(s_zl_kn), ku = T(s_zl_kus), k50 = T(s_zl_k50), km = T(s_zl_kmax), px = T(s_zl_px);
    #undef T
    printf("[zph] per 5s: helper (%d%s) %lld windows %lld us, late lanes %lld runs %lld us, beside the sound %lld runs %lld us, %lld jobs, "
           "past the wait %lld (%lld us, max %lld); lanes started >100 us after their fill %lld (%lld us; RenJobs %lld, %lld us); "
           "threads >100 us from wake to run %lld (%lld us, max %lld); instance lock taken by others %lld (%lld us, >50 us %lld, max %lld); "
           "retired for a waiting thread %lld\n",
           g_zp_helper, s_zh_main.allow ? "" : ", not allowed", w, wu, r0, u0, r1, u1, j, tn, tu, tm, ln, lu, lr, lru, wn, wus, wm, kn, ku, k50, km, px);
    if (g_zp_cpu) {
        char b[900]; int o = 0;
        for (int i = 0; i < 32 && o < (int)sizeof b - 100; i++) {
            const long long n = __atomic_exchange_n(&s_zc_n[i], 0, __ATOMIC_RELAXED), wl = __atomic_exchange_n(&s_zc_wall[i], 0, __ATOMIC_RELAXED),
                            cp = __atomic_exchange_n(&s_zc_cpu[i], 0, __ATOMIC_RELAXED), vo = __atomic_exchange_n(&s_zc_vol[i], 0, __ATOMIC_RELAXED),
                            in = __atomic_exchange_n(&s_zc_inv[i], 0, __ATOMIC_RELAXED);
            if (n) o += snprintf(b + o, sizeof b - (size_t)o, " %d: %lld runs %lld/%lld (%lld, %lld);", i, n, wl / 1000, cp / 1000, vo, in);
        }
        b[o] = 0;
        printf("[zph-cpu] per 5s, a workload: runs, ms of time / of processor (switches: slept, forced):%s\n", b);
    }
}
