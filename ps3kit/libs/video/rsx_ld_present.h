/* rsx_ld_present.h -- LD_SPLIT_PRESENT: the frame's Present made by the recorder thread ("rsx record").
 *
 * With LD_SPLIT the recorder makes every D3D12 call but Present: the walker waited until the recorder had made the
 * frame's ExecuteCommandLists and Signal (lrs_wait_queue) and then called Present itself. On the PS5 (v00.99 logs, play
 * at 35-53 fps) that wait was 0.35-0.67 ms a frame and the Present 0.10-0.14 ms (0.62-1.13 ms in the runs with an early
 * submit every 1000 us instead of 300): the thread that limits the frame rate standing still. Here the Present is one
 * more record in the ring, right behind the frame's submission (lrs_q_present), and the walker goes on with the next
 * frame.
 *
 * What stays the same:
 *   - the queue sees ExecuteCommandLists, Signal, Present of every frame in the same order (one ring, one consumer);
 *   - the GPU's frames in flight: ld_flush waits for the frame before last's fence as before;
 *   - at most ONE Present is outstanding: the next ld_present first waits for it (ld_pq_begin);
 *   - the back buffer the next frame draws into: the swap chain's index moves on inside Present, so the walker counts
 *     it itself while a Present is outstanding (ld_pq_bbi). ps5_d3d12.c / ps4_d3d12.c: (index + 1) % buffers at every
 *     Present, whatever its result. The recorder compares the index with the swap chain's before and after EVERY
 *     queued Present; one difference and no Present is queued again in this run;
 *   - a held frame (LD_PSO_LOAD_HOLD) calls no Present and moves no index, as before;
 *   - a failing Present (device lost): the recorder executes no list after it (lrs_fail, as after its other calls'
 *     failures) and the walker hears of it at its next flush (ld_split_check) or as the next ld_present's result: one
 *     frame later than before.
 *
 * The old path is taken, complete, for a frame (the reasons in the [pq] line):
 *   off                  LD_SPLIT_PRESENT=0 or g_ld_split_present_want 0
 *   no recorder          LD_SPLIT off, an OFF window of LD_SPLIT_AB, a direct section (movie frames, any thread)
 *   frame generation     FSR 3's generation or anti-aliasing on, or an upscaler choice waiting (ps5_upscaler_frame):
 *                        they submit to the queue and hand the swap chain this frame's inputs right before Present
 *   loading              g_ps3_load_turbo (no vsync, frames dropped)
 *   display-limited      Present waits for the display (menus, 60 fps): that wait paces the game, and a frame already
 *                        queued behind it would only add latency. The average length of the last Presents (1/8 a frame)
 *                        above LD_SPLIT_PRESENT_BLOCK_US (default 2500); back in the ring below 60% of it. Starts high,
 *                        so the boot begins with the old path. The loading screen's Presents do not count (made without
 *                        vsync, they say nothing about the frames after them); those of a game played with VSync off do
 *   failed / index       a recorder call failed / the index rule above did not hold
 *
 * LD_SPLIT_PRESENT      1 as above; 0 (default) the old path; 2: 1 + the walker's own
 *                       index compared with the swap chain's at every frame (it waits for the Present: not for speed)
 *                       and the [pq] line always
 * LD_SPLIT_PRESENT_STATS=1  the [pq] line every 5 s in mode 0 and 1 too (else only when something is wrong)
 * g_ld_split_present_want   the lab's live switch: -1 as LD_SPLIT_PRESENT says, 0 / 1 / 2; read once at every Present
 *
 * Included once, from rsx_live_draw.c, before ld_present. */
#ifndef RSX_LD_PRESENT_H
#define RSX_LD_PRESENT_H

volatile int g_ld_split_present_want = -1;

enum { LD_PQ_QUEUED, LD_PQ_OFF, LD_PQ_NOREC, LD_PQ_FG, LD_PQ_TURBO, LD_PQ_BLOCK, LD_PQ_FAIL, LD_PQ_INDEX, LD_PQ_N };
#define LD_PQ_BUCKETS 200u   /* the interval between two Present calls, 0.5 ms each */
static __attribute__((used)) struct {
    /* the walker's (or the movie frame's thread, which the walker waits for) */
    _Alignas(64) int env;        /* -1 not read */
    int mode;                    /* this Present's: g_ld_split_present_want or env */
    int stats;
    u32 block_us, avg_us;        /* LD_SPLIT_PRESENT_BLOCK_US; the last Presents' average length */
    int blocked, bad;            /* display-limited now; an index difference was seen */
    int why, out;                /* this frame's LD_PQ_*; 1: a queued Present not collected yet */
    u64 pos;                     /* the ring position behind it */
    u32 next, drawn;             /* the back buffer after it; the one this frame was drawn into */
    int have_drawn;
    u32 serial;
    unsigned long long t_begin, t_line;
    u64 n[LD_PQ_N], wait_n, wait_us, walk_us, own_idx, chk_idx, bad_idx;
    /* whoever makes the Present: the recorder, or the walker while none is outstanding (never both) */
    _Alignas(64) u32 r_us;
    HRESULT r_hr;                /* its result */
    u32 r_serial;
    unsigned long long r_last;
    u64 r_n, r_sum_us, r_max_us, r_bad_idx, r_bad_serial, r_bad_ops, r_fail;
    u32 r_gap[LD_PQ_BUCKETS + 1u];
    _Alignas(64) char end_;
} s_pq = { .env = -1, .avg_us = 16000u, .blocked = 1 };

/* One Present was made, on this thread: its length and the time since the one before it. */
static void ld_pq_note(unsigned long long t0, unsigned long long t1)
{
    const u64 d = t1 - t0;
    s_pq.r_us = d > 1000000u ? 1000000u : (u32)d;
    s_pq.r_n++; s_pq.r_sum_us += d;
    if (d > s_pq.r_max_us) s_pq.r_max_us = d;
    if (s_pq.r_last) {
        const u64 b = (t0 - s_pq.r_last) / 500u;
        s_pq.r_gap[b < LD_PQ_BUCKETS ? b : LD_PQ_BUCKETS]++;
    }
    s_pq.r_last = t0;
}
/* The recorder: the record's Present (lrs_q_present). */
static void ld_pq_exec(IDXGISwapChain3* sc, u32 sync, u32 flags, u32 idx, u32 serial, u64 ops)
{
    extern unsigned long long ps3_qpc_us(void);
    const u32 i0 = sc->lpVtbl->GetCurrentBackBufferIndex(sc);
    const unsigned long long t0 = ps3_qpc_us();
    const HRESULT hr = sc->lpVtbl->Present(sc, sync, flags);
    const unsigned long long t1 = ps3_qpc_us();
    const u32 i1 = sc->lpVtbl->GetCurrentBackBufferIndex(sc);
    s_pq.r_hr = hr;
    if (FAILED(hr)) { s_pq.r_fail++; lrs_fail(hr, "Present"); }
    if (i0 != idx || (i1 != (idx + 1u) % LD_SWAP_BUFFERS && SUCCEEDED(hr))) {
        if (s_pq.r_bad_idx++ < 4u)
            fprintf(stderr, "[pq] Present %u: drawn into back buffer %u, the swap chain's %u before and %u after it\n",
                    serial, idx, i0, i1);
    }
    if (serial != s_pq.r_serial + 1u && s_pq.r_bad_serial++ < 4u)
        fprintf(stderr, "[pq] Present %u after %u (lost or repeated)\n", serial, s_pq.r_serial);
    s_pq.r_serial = serial;
    if (s_lrs.c_exec + s_lrs.c_signal + s_lrs.c_present != ops && s_pq.r_bad_ops++ < 4u)
        fprintf(stderr, "[pq] Present %u: %llu queue operations recorded before it, %llu made\n", serial,
                (unsigned long long)ops, (unsigned long long)(s_lrs.c_exec + s_lrs.c_signal + s_lrs.c_present));
    ld_pacing_note(sc, sync != 0u, t0);
    ld_pq_note(t0, t1);
}
/* A Present's length into the average and the display-limited answer. */
static void ld_pq_average(u32 us)
{
    s_pq.avg_us = (u32)(((u64)s_pq.avg_us * 7u + us) / 8u);
    if (s_pq.avg_us > s_pq.block_us) s_pq.blocked = 1;
    else if ((u64)s_pq.avg_us * 10u < (u64)s_pq.block_us * 6u) s_pq.blocked = 0;
}
/* [pq] every 5 s (nothing outstanding: the recorder's fields stand still). */
static void ld_pq_line(unsigned long long now)
{
    static const char* const why[LD_PQ_N] = { "queued", "off", "no recorder", "frame generation", "loading",
                                              "display-limited", "failed", "index" };
    if (!s_pq.t_line) s_pq.t_line = now;
    if (now - s_pq.t_line < 5000000ull) return;
    static u64 errs0;
    const u64 errs = s_pq.bad_idx + s_pq.r_bad_idx + s_pq.r_bad_serial + s_pq.r_bad_ops + s_pq.r_fail;
    if (s_pq.stats || s_pq.mode == 2 || errs != errs0) {
        char w[200]; int k = 0; u64 frames = 0;
        for (int i = 0; i < LD_PQ_N; i++) {
            frames += s_pq.n[i];
            if (s_pq.n[i] && k < (int)sizeof w - 40)
                k += snprintf(w + k, sizeof w - (size_t)k, "%s%s %llu", k ? ", " : "", why[i], (unsigned long long)s_pq.n[i]);
        }
        if (!k) snprintf(w, sizeof w, "none");
        u32 n = 0, top = 0, c = 0; double pc[3] = { 0, 0, 0 };
        for (u32 i = 0; i <= LD_PQ_BUCKETS; i++) if (s_pq.r_gap[i]) { n += s_pq.r_gap[i]; top = i; }
        for (u32 i = 0, p = 0; i <= LD_PQ_BUCKETS && p < 3u; i++) {
            static const u32 pct[3] = { 50u, 95u, 99u };
            c += s_pq.r_gap[i];
            while (p < 3u && n && (u64)c * 100u >= (u64)n * pct[p]) pc[p++] = (i + 1u) * 0.5;
        }
        fprintf(stderr, "[pq] per 5s (LD_SPLIT_PRESENT %d): Presents: %s; the walker in ld_present %.2f ms a frame, waited "
                        "for the last Present %llu times (%.1f ms); Present %.2f ms (longest %.1f, average now %.2f); "
                        "between Presents p50 %.1f, p95 %.1f, p99 %.1f, longest %.1f ms; own index %llu times (%llu compared); "
                        "since the start: index wrong %llu + %llu, Presents lost %llu, before their submission %llu, failed %llu\n",
                s_pq.mode, w, frames ? (double)s_pq.walk_us / 1000.0 / (double)frames : 0.0,
                (unsigned long long)s_pq.wait_n, (double)s_pq.wait_us / 1000.0,
                s_pq.r_n ? (double)s_pq.r_sum_us / 1000.0 / (double)s_pq.r_n : 0.0, (double)s_pq.r_max_us / 1000.0,
                (double)s_pq.avg_us / 1000.0, pc[0], pc[1], pc[2], n ? (top + 1u) * 0.5 : 0.0,
                (unsigned long long)s_pq.own_idx, (unsigned long long)s_pq.chk_idx, (unsigned long long)s_pq.bad_idx,
                (unsigned long long)s_pq.r_bad_idx, (unsigned long long)s_pq.r_bad_serial, (unsigned long long)s_pq.r_bad_ops,
                (unsigned long long)s_pq.r_fail);
    }
    errs0 = errs;
    memset(s_pq.n, 0, sizeof s_pq.n);
    memset(s_pq.r_gap, 0, sizeof s_pq.r_gap);
    s_pq.wait_n = s_pq.wait_us = s_pq.walk_us = s_pq.own_idx = s_pq.chk_idx = 0;
    s_pq.r_n = s_pq.r_sum_us = s_pq.r_max_us = 0;
    s_pq.t_line = now;
}
/* LD_PQ_QUEUED, or why this Present is the walker's own. */
static int ld_pq_why(void)
{
    HRESULT hr; const char* what;
    if (s_pq.mode <= 0) return LD_PQ_OFF;
    if (!s_lrs.active || !s_lrs.thread || s_lrs.in_direct) return LD_PQ_NOREC;
    if (s_fsr3.on || s_fsr3.scale_on) return LD_PQ_FG;
#if defined(__PROSPERO__)
    if (__atomic_load_n(&s_ps5up.req, __ATOMIC_RELAXED)) return LD_PQ_FG;
#endif
    if (g_ps3_load_turbo) return LD_PQ_TURBO;
    if (s_pq.bad) return LD_PQ_INDEX;
    if (lrs_failed(&hr, &what)) return LD_PQ_FAIL;
    if (s_pq.blocked) return LD_PQ_BLOCK;
    return LD_PQ_QUEUED;
}
/* The queued Present, if any, has been made when this returns. */
static void ld_pq_wait(void)
{
    if (!s_pq.out || !s_lrs.active || !s_lrs.thread) return;   /* (not active: the ring was drained) */
    const u64 us = s_pq.wait_us;
    lrs_wait_pos(s_pq.pos, &s_pq.wait_n, &s_pq.wait_us);
    g_ld_present_us += (long long)(s_pq.wait_us - us);
}
/* ld_present, first: the last queued Present is over and its length and errors are read. 1: this one may be queued
 * (ld_pq_queue asks again); 0: it is the walker's own, after lrs_wait_queue as before; -1: the last one failed
 * (s_pq.r_hr): no Present after it, as when the walker made it. */
static int ld_pq_begin(void)
{
    extern unsigned long long ps3_qpc_us(void);
    if (s_pq.env < 0) {
        const char* e = getenv("LD_SPLIT_PRESENT");
        const int dflt = 0;   /* off: v00.99, third area on the PS5, 43.8 fps with it, 44.6 without, and ten times
                                  * the late object counts (the recorder has no time to spare there) */
        s_pq.env = e && *e >= '0' && *e <= '2' ? *e - '0' : dflt;
        e = getenv("LD_SPLIT_PRESENT_BLOCK_US");
        s_pq.block_us = e && atoi(e) > 0 ? (u32)atoi(e) : 2500u;
        e = getenv("LD_SPLIT_PRESENT_STATS");
        s_pq.stats = e && e[0] == '1';
        if (s_pq.env && s_lrs.thread)
            fprintf(stderr, "[pq] LD_SPLIT_PRESENT=%d: Present on the \"rsx record\" thread while it takes under %u us\n",
                    s_pq.env, s_pq.block_us);
    }
    s_pq.t_begin = ps3_qpc_us();
    const int lab = g_ld_split_present_want;
    s_pq.mode = lab >= 0 && lab <= 2 ? lab : s_pq.env;
    if (s_pq.out) {
        ld_pq_wait();
        s_pq.out = 0;
        ld_pq_average(s_pq.r_us);
        if (s_pq.r_bad_idx || s_pq.r_bad_serial || s_pq.r_bad_ops) s_pq.bad = 1;
        ld_pq_line(s_pq.t_begin);
        if (FAILED(s_pq.r_hr)) return -1;
    }
    s_pq.why = ld_pq_why();
    return s_pq.why == LD_PQ_QUEUED;
}
/* ld_present, in place of the Present: 1 = queued behind the frame's submission. 0: something changed since
 * ld_pq_begin (LD_SPLIT_AB, an upscaler choice from another thread); the submission has been made, the caller goes on
 * as before. t0: ld_present's, for g_ld_present_us (the walker's time only, on this path). */
static int ld_pq_queue(IDXGISwapChain3* sc, int vsync, unsigned long long t0)
{
    extern unsigned long long ps3_qpc_us(void);
    s_pq.why = ld_pq_why();
    if (s_pq.why == LD_PQ_QUEUED) {
        const u32 i = sc->lpVtbl->GetCurrentBackBufferIndex(sc);   /* none outstanding: it stands still */
        if (s_pq.have_drawn && s_pq.drawn == i) {
            s_pq.have_drawn = 0;
            s_pq.next = (i + 1u) % LD_SWAP_BUFFERS;
            lrs_q_present(sc, vsync ? 1u : 0u, !vsync && g_ld_tearing ? DXGI_PRESENT_ALLOW_TEARING : 0u, i, ++s_pq.serial);
            s_pq.pos = s_lrs.w;
            s_pq.out = 1;
            s_pq.n[LD_PQ_QUEUED]++;
            const unsigned long long now = ps3_qpc_us();
            s_pq.walk_us += now - s_pq.t_begin;
            g_ld_present_us += (long long)(now - t0);
            return 1;
        }
        s_pq.bad = 1; s_pq.bad_idx++;
        fprintf(stderr, "[pq] the frame was drawn into back buffer %d, the swap chain's is %u: no Present is queued any more\n",
                s_pq.have_drawn ? (int)s_pq.drawn : -1, i);
        s_pq.why = LD_PQ_INDEX;
    }
    lrs_wait_queue();
    return 0;
}
/* ld_present, last on the old path: the walker's own Present is made (t0: just before it). */
static void ld_pq_direct(int vsync, unsigned long long t0)
{
    extern unsigned long long ps3_qpc_us(void);
    const unsigned long long now = ps3_qpc_us();
    s_pq.n[s_pq.why]++;
    s_pq.walk_us += now - s_pq.t_begin;
    ld_pq_note(t0, now);
    if (vsync || !g_ps3_load_turbo) ld_pq_average(s_pq.r_us);   /* (VSync off by choice: they count, or `blocked` never ends) */
    ld_pq_line(now);
}
/* The back buffer this frame draws into, in place of the swap chain's GetCurrentBackBufferIndex: while the last
 * frame's Present is still in the ring its index has not moved on yet, and it will. */
static u32 ld_pq_bbi(IDXGISwapChain3* sc)
{
    u32 i;
    if (s_pq.out && s_lrs.active && __atomic_load_n(&s_lrs_r.v, __ATOMIC_ACQUIRE) < s_pq.pos) {
        i = s_pq.next;
        s_pq.own_idx++;
        if (s_pq.mode == 2) ld_pq_wait();
    } else i = sc->lpVtbl->GetCurrentBackBufferIndex(sc);
    if (s_pq.out && (s_pq.mode == 2 || i != s_pq.next)) {   /* made by now: the rule against the swap chain */
        const u32 t = sc->lpVtbl->GetCurrentBackBufferIndex(sc);
        s_pq.chk_idx++;
        if (t != s_pq.next) {
            if (s_pq.bad_idx++ < 4u)
                fprintf(stderr, "[pq] back buffer %u after a queued Present, expected %u: no Present is queued any more\n", t, s_pq.next);
            s_pq.bad = 1;
            i = t;
        }
    }
    s_pq.drawn = i;
    s_pq.have_drawn = 1;
    return i;
}
#endif /* RSX_LD_PRESENT_H */
