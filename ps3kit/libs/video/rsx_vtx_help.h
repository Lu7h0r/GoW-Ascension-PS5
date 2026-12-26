/* LD_VTX_HELP (v01.05): the draws' vertices converted by the recorder thread. Included once into rsx_live_draw.c, before
 * rsx_vtx_late.h.
 *
 * Where the draw thread sets the frame (chapter 18: ~2,270 draws, never idle) about a quarter of its time went into turning
 * the vertices the SPUs just wrote into the vertex ring's: work that mostly waits for memory another core holds. The
 * recorder ("rsx record", LD_SPLIT) runs on the other half of the same core and has most of its time to spare: it can do that
 * waiting. A draw that rsx_vtx_late.h holds back until its place in the ring is known, and whose references are one run
 * (LD_VTX_RUN), is handed over instead of converted: positions only (LD_VTX_POS) or a whole plan, copied into the job.
 * The draw thread goes on recording it.
 *
 * What a job reads is the guest's memory, as before, so it must be done before anything tells the guest that the RSX has
 * passed the draw, and before the GPU gets the list: the places LD_VTX_ASYNC marked (rsx_live_draw_vtx_join: semaphores,
 * references, reports but the ZPASS ones, flips, user commands, 2D writes and the end of a pass; and every ld_flush). There
 * ld_vh_join does what the recorder has not begun and waits for the one it is in. EDGE releases a label after every one of its
 * draws; those go through the same queue, behind the draw's conversion (rsx_live_draw_label_later): the SPUs see the
 * buffer free a microsecond later, nobody waits. (LD_VTX_ASYNC, the older try, copied the guest's bytes first instead,
 * which is the slow half of the work, and was no faster.)
 * The recorder never has to be there: busy, asleep or taken off its processor, the draw thread does the work itself.
 * (A thread of its own for it, on that processor, with the recorder moved beside the SPU workers: chapter 18 -0.9 ms a frame, but
 * +0.2 ms wherever the SPUs set the frame.)
 *
 * LD_VTX_HELP=0: off, the draw thread converts (the lab's "sw vhelp 0|1" changes it at any time). [vtx-help] every 5 s with
 * LD_VTX_HELP_STATS=1. */
volatile int g_ld_vtx_help = -1;   /* -1 not read yet, 0 off, 1 on */
static int ld_vcopy_nt(void);
__attribute__((target("avx2"))) static void ld_copy_nt(void* dst, const void* src, size_t n);
#define LD_VH_JOBS 128u            /* power of two */
#define LD_VH_BEHIND 16u           /* so many not begun: the draw thread does one itself */
#define LD_VH_CHUNK 12288u         /* converted and copied this much at a time: both stay in the first-level cache */
typedef struct __attribute__((aligned(64))) {
    u32 kind;                      /* 1 positions only, 2 the plan's every slot but plan.skip, 3 a label */
    u32 v0, base, n, stride, ahead, csr;
    u32 addr, val;                 /* kind 3: a label's address and value */
    u64 done;                      /* (__atomic) the number after the last job of this place that is finished */
    u8* dst;
    rsx_vertex_fetch_plan plan;
} ld_vh_job;
static ld_vh_job* s_vh_job;
static struct __attribute__((aligned(64))) { u64 v; char pad[56]; } s_vh_put, s_vh_claim;   /* jobs handed over; begun (__atomic) */
static struct __attribute__((aligned(64))) {
    u64 joined;                    /* every job below it is done (the draw thread's own) */
    int state;                     /* 0 not started, 1 runs, -1 cannot */
    DWORD owner;
    u8* end;                       /* where the last job's bytes end */
    long long pos, whole, verts, full, stolen, joins, waits, labels, wakes; unsigned long long wait_tsc;
} s_vh;

static inline int ld_vh_done(u64 k) { return __atomic_load_n(&s_vh_job[k & (LD_VH_JOBS - 1u)].done, __ATOMIC_ACQUIRE) > k; }
/* Every job before k is finished. (Two threads run jobs, one each: at most one of them is still in the other's hands.) */
static void ld_vh_all_before(u64 k)
{
    static u64 s_below;   /* (__atomic) all under it are; may lag */
    u64 p = __atomic_load_n(&s_below, __ATOMIC_ACQUIRE);
    if (k > LD_VH_JOBS && p < k - LD_VH_JOBS) p = k - LD_VH_JOBS;   /* (places are given out again only once they are finished) */
    for (; p < k; p++) while (!ld_vh_done(p)) _mm_pause();
    __atomic_store_n(&s_below, k, __ATOMIC_RELEASE);
}
extern void vm_write32(uint32_t a, uint32_t v);
static void ld_vh_run(u64 k, u8* chunk)
{
    ld_vh_job* j = &s_vh_job[k & (LD_VH_JOBS - 1u)];
    if (j->kind == 3u) {   /* the guest may use the buffers of the draws before it again: after their conversion */
        ld_vh_all_before(k);
        vm_write32(j->addr, j->val);
        __atomic_store_n(&j->done, k + 1u, __ATOMIC_RELEASE);
        return;
    }
    if (_mm_getcsr() != j->csr) _mm_setcsr(j->csr);   /* the same rounding as the thread that would have done it */
    if (j->kind == 1u && rsx_vertex_fetch_pos_nt(&j->plan, j->v0, j->base, j->n, j->dst, j->ahead)) ;
    else {
        const u32 per = LD_VH_CHUNK / j->stride;   /* (at least 48: sixteen slots) */
        for (u32 c = 0; c < j->n; c += per) {
            const u32 n = j->n - c < per ? j->n - c : per;
            rsx_vertex_fetch_run(&j->plan, j->v0 + c, j->base, n, chunk);   /* (cannot fail: ld_vh_take) */
            ld_copy_nt(j->dst + (size_t)c * j->stride, chunk, (size_t)n * j->stride);
        }
        _mm_sfence();
    }
    __atomic_store_n(&j->done, k + 1u, __ATOMIC_RELEASE);
}
/* The oldest job nobody has begun. 0: none. */
static int ld_vh_claim_run(u8* chunk)
{
    u64 c = __atomic_load_n(&s_vh_claim.v, __ATOMIC_ACQUIRE);
    do {
        if (c >= __atomic_load_n(&s_vh_put.v, __ATOMIC_ACQUIRE)) return 0;
    } while (!__atomic_compare_exchange_n(&s_vh_claim.v, &c, c + 1u, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
    ld_vh_run(c, chunk);
    return 1;
}
/* The recorder's side (rsx_ld_split.h lrs_main): after every record it replays, and while it has none. */
static int ld_vh_poll(void)
{
    static __attribute__((aligned(64))) u8 chunk[LD_VH_CHUNK + 64];
    if (__atomic_load_n(&s_vh_claim.v, __ATOMIC_RELAXED) >= __atomic_load_n(&s_vh_put.v, __ATOMIC_ACQUIRE)) return 0;
    const u32 csr = _mm_getcsr();   /* (this thread builds pipelines too: its own rounding stays) */
    const int r = ld_vh_claim_run(chunk);
    if (_mm_getcsr() != csr) _mm_setcsr(csr);
    return r;
}
static int ld_vh_awake(unsigned long long last)   /* ~0.3 ms without a draw: between frames, it may sleep */
{
    return g_ld_vtx_help > 0 && s_vh.state > 0 && __rdtsc() - last < 480000ull;
}
static __attribute__((noinline, cold)) int ld_vh_start(void)
{
    if (g_ld_vtx_help < 0) { const char* e = getenv("LD_VTX_HELP"); g_ld_vtx_help = !(e && *e == '0'); }
    if (!g_ld_vtx_help) return 0;
    s_vh.state = -1;
    if (s_lrs.mode != 1 || !rsx_vertex_run_ok() || !ld_vcopy_nt()) return 0;   /* no recorder thread (LD_SPLIT=0), an old CPU */
    u8* mem = (u8*)calloc(1, LD_VH_JOBS * sizeof(ld_vh_job) + 64);
    if (!mem) return 0;
    s_vh_job = (ld_vh_job*)(((uintptr_t)mem + 63u) & ~(uintptr_t)63u);
    s_vh.owner = GetCurrentThreadId();
    s_vh.state = 1;
    fprintf(stderr, "[vtx-help] LD_VTX_HELP: the recorder thread converts the vertices%c", 10);
    return 1;
}
/* May the draw's conversion go to the helper? (Asked at the fetch, for draws that would not wait otherwise.) */
static inline int ld_vh_on(void)
{
    if (__builtin_expect(g_ld_vtx_help <= 0, 0)) return g_ld_vtx_help < 0 && ld_vh_start();
    return s_vh.state > 0 || (!s_vh.state && ld_vh_start());
}
static __attribute__((noinline)) void ld_vh_wait(u64 put)
{
    static __attribute__((aligned(64))) u8 chunk[LD_VH_CHUNK + 64];
    if (GetCurrentThreadId() != s_vh.owner) {   /* a flush from another thread (a debug path): the owner's books are left alone */
        for (u64 k = put > LD_VH_JOBS ? put - LD_VH_JOBS : 0; k < put; k++) while (!ld_vh_done(k)) _mm_pause();
        return;
    }
    const u32 csr = _mm_getcsr();
    unsigned long long t0 = 0;
    for (;;) {
        while (s_vh.joined < put && ld_vh_done(s_vh.joined)) s_vh.joined++;
        if (s_vh.joined >= put) break;
        if (!t0) { t0 = __rdtsc(); s_vh.waits++; }
        if (ld_vh_claim_run(chunk)) { s_vh.stolen++; continue; }
        _mm_pause();
    }
    if (_mm_getcsr() != csr) _mm_setcsr(csr);
    if (t0) s_vh.wait_tsc += __rdtsc() - t0;
}
/* Every conversion handed over is in the ring. */
static void ld_vh_join(void)
{
    const u64 put = s_vh_put.v;   /* (written by this thread) */
    if (s_vh.joined == put) return;
    s_vh.joins++;
    ld_vh_wait(put);
}
/* Before a draw's vertices go to the ring at dst, by whomever: a draw that was dropped after it was handed over (no pipeline
 * yet) left its place to the next one, and the helper may still be writing there. */
static inline void ld_vh_ring(const u8* dst)
{
    if (s_vh.joined != s_vh_put.v && dst < s_vh.end) ld_vh_join();
}
/* The draw's vertices, one run (s_vr), to the ring at dst by the helper. 0: not taken. */
static int ld_vh_take(u32 kind, u32 stride, u8* dst, u32 ahead)
{
    if (g_ld_vtx_help <= 0 || s_vh.state <= 0 || !s_vr.on || ((uintptr_t)dst & 15u) || !stride || stride > 256u) return 0;
    const u64 put = s_vh_put.v;
    if (put - s_vh.joined >= LD_VH_JOBS) {   /* the queue is full of jobs not looked at: look */
        while (s_vh.joined < put && ld_vh_done(s_vh.joined)) s_vh.joined++;
        if (put - s_vh.joined >= LD_VH_JOBS) { s_vh.full++; return 0; }
    }
    if (put - __atomic_load_n(&s_vh_claim.v, __ATOMIC_RELAXED) >= LD_VH_BEHIND) {   /* the recorder is in something long (a submission): one is done here */
        static __attribute__((aligned(64))) u8 chunk[LD_VH_CHUNK + 64];
        if (ld_vh_claim_run(chunk)) s_vh.stolen++;
    }
    ld_vh_job* j = &s_vh_job[put & (LD_VH_JOBS - 1u)];
    j->kind = kind; j->v0 = s_vr.v0; j->base = s_vr.base; j->n = dc.n_refs; j->stride = stride; j->ahead = ahead;
    j->csr = _mm_getcsr(); j->dst = dst;
    if (kind == 1u) {   /* the parts rsx_vertex_fetch_pos_nt reads */
        const u32 a = dc.fetch_plan.layout.attrs[0];
        j->plan.layout.count = 1; j->plan.layout.stride = 16u; j->plan.layout.attrs[0] = (u8)a; j->plan.skip = 0;
        j->plan.attr[a] = dc.fetch_plan.attr[a];
        s_vh.pos++;
    } else { j->plan = dc.fetch_plan; s_vh.whole++; }
    s_vh.verts += dc.n_refs;
    s_vh.end = dst + (size_t)dc.n_refs * stride;
    __atomic_store_n(&s_vh_put.v, put + 1u, __ATOMIC_RELEASE);
    if (__builtin_expect(__atomic_load_n(&s_lrs_csleep.v, __ATOMIC_RELAXED) != 0, 0)) { s_vh.wakes++; lrs_wake_consumer(); }   /* (missed: it looks again within 1 ms) */
    return 1;
}
/* The FIFO walker's label writes (0x1D74, cellGcmSetWriteTextureLabel: EDGE's, after every one of its draws: the SPUs may
 * use the draw's vertex buffer again). With conversions still to do, the label waits its turn behind them, written by
 * whoever gets there; waiting for them here would be waiting after every draw. Anything else the guest can see joins, so
 * nothing overtakes a label. 0: written by the caller (everything before it is done then). */
int rsx_live_draw_label_later(uint32_t addr, uint32_t val)
{
    const u64 put = s_vh_put.v;
    if (s_vh.joined != put && GetCurrentThreadId() == s_vh.owner) while (s_vh.joined < put && ld_vh_done(s_vh.joined)) s_vh.joined++;
    /* nothing pending, or more than conversions is (LD_WB_SYNC's write-back, LD_VTX_ASYNC), or no room: as at any label */
    if (s_vh.joined == put || g_ld_wb_sync_pending || g_vx.workers > 0 || put - s_vh.joined >= LD_VH_JOBS || GetCurrentThreadId() != s_vh.owner) {
        rsx_live_draw_vtx_join();
        return 0;
    }
    lrs_publish_pending();   /* (as rsx_live_draw_vtx_join) */
    ld_vh_job* j = &s_vh_job[put & (LD_VH_JOBS - 1u)];
    j->kind = 3u; j->addr = addr; j->val = val;
    s_vh.labels++;
    __atomic_store_n(&s_vh_put.v, put + 1u, __ATOMIC_RELEASE);
    return 1;   /* (the recorder is awake: a conversion went before it) */
}
static void ld_vh_report(void)
{
    static int st = -1;
    if (st < 0) { const char* e = getenv("LD_VTX_HELP_STATS"); st = e && *e && *e != '0'; }
    if (!st) return;
    static long long l[8]; static unsigned long long lt;
    fprintf(stderr, "[vtx-help] per 5s (LD_VTX_HELP=%d): positions %lld, whole %lld draws, %lld vertices; queue full %lld; joins with work left %lld, waited in "
                    "%lld, %lld kcycles; done by the draw thread %lld; labels %lld; woken %lld in all%c", g_ld_vtx_help, s_vh.pos - l[0], s_vh.whole - l[1], s_vh.verts - l[2],
            s_vh.full - l[3], s_vh.joins - l[4], s_vh.waits - l[5], (long long)((s_vh.wait_tsc - lt) / 1000u), s_vh.stolen - l[6], s_vh.labels - l[7], s_vh.wakes, 10);
    l[7] = s_vh.labels;
    l[0] = s_vh.pos; l[1] = s_vh.whole; l[2] = s_vh.verts; l[3] = s_vh.full; l[4] = s_vh.joins; l[5] = s_vh.waits; l[6] = s_vh.stolen; lt = s_vh.wait_tsc;
}
