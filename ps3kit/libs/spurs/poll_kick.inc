/* SPURS_POLL_KICK (v01.01, default off: no gain in the bull fight, 0.00 ms a frame, error 0.18; =1: on; live: the lab's "sw pollkick 0|1"). Included by cellSpurs.c.
 *
 * The Wws job manager asks the kernel whether to go on (cellSpursModulePoll) between two jobs, but only once its timer
 * has run out: LS 0x2DE0 compares the decrementer with LS 0x15A0 and takes the next deadline from the table at LS 0x15B0,
 * 155 us on SPUs 0-4 and 38 us on SPU 5. So work with a better priority that the main thread announces with
 * cellSpursReadyCountStore waits for up to 155 us and a job on every SPU that is at something else: in the traces of the
 * bull fight an SPU came out of EDGE to the animation jobs (wid 3) 70-77 us (median) and 160-180 us (nine in ten) after
 * the first one, while the main thread stood at the end of their ring.
 * Now such a store marks the SPUs that would yield if they asked: those whose workload has a worse priority there than the
 * one announced, the worst first, and no more of them than the workload still wants. A marked SPU's timer counts as run
 * out at its next job (spurs_poll_soon, which ascension's tools/pollsoon_patch.py puts in front of LS 0x2DE0's look at it).
 * The question and the kernel's answer are as before, only up to 155 us earlier; the module does the same on a console
 * whose timer happens to run out then. Without the hook in LS 0x2DE0 the marks do nothing. */
volatile int g_spurs_poll_kick = -1;
static __declspec(align(64)) struct { volatile u32 now; char pad[60]; } s_poll_mark[8];   /* by SPU number */
static volatile long long s_poll_marks, s_poll_taken;

static u32 poll_kick_prio(struct SpursInst* si, u32 w, u32 sn, int cur)   /* as spurs_poll_select reads them */
{
    const u32 lp = lane_prio(w, sn);
    return lp ? (wkl_prio(si->ea, w, sn) ? lp : 0u) : gb_g6_prio(w, wkl_prio(si->ea, w, sn), si->active[3], cur, 1);
}
/* A ready count was stored from the PPU (the instance lock held). */
static void spurs_poll_kick(struct SpursInst* si, u32 wid, u32 value)
{
    if (__builtin_expect(g_spurs_poll_kick <= 0, 0)) {
        if (g_spurs_poll_kick == 0) return;
        const char* e = getenv("SPURS_POLL_KICK");
        g_spurs_poll_kick = e && *e == '1';
        if (!g_spurs_poll_kick) return;
    }
    if (value <= si->active[wid] || !spurs_ready_level() || !spurs_prio_sched()) return;
    int want = (int)(value - si->active[wid]);
    u32 worse[6] = { 0 };   /* by how much the workload there is less important; 0: not to be asked */
    for (u32 sn = 0; sn < 6u && sn < si->nspus; sn++) {
        const struct SpursPmSlot* const slot = &si->slots[sn];
        const u32 p = poll_kick_prio(si, wid, sn, 0);
        if (!p) continue;
        if (!slot->busy) { want--; continue; }   /* the kernel fills it without a question */
        const u32 cur = slot->wid;
        if (cur == wid || cur >= SPURS_MAX_WID) continue;
        const u32 c = poll_kick_prio(si, cur, sn, 1);
        if (p < c) { if (s_poll_mark[sn].now) want--; else worse[sn] = c - p; }
    }
    while (want-- > 0) {
        u32 b = 0;
        for (u32 sn = 1; sn < 6u; sn++) if (worse[sn] > worse[b]) b = sn;
        if (!worse[b]) break;
        worse[b] = 0;
        __atomic_store_n(&s_poll_mark[b].now, 1u, __ATOMIC_RELAXED);
        s_poll_marks++;
    }
}
/* The job manager is about to look at its timer; ls: its local store (tools/pollsoon_patch.py). */
void spurs_poll_soon(uint8_t* ls)
{
    volatile u32* const m = &s_poll_mark[ls[0x1CB] & 7u].now;   /* 0x1C8: spuNum */
    if (__builtin_expect(*m == 0, 1)) return;
    *m = 0;
    memset(ls + 0x15A0, 0, 16);   /* no deadline: as before its first question */
    __atomic_add_fetch(&s_poll_taken, 1, __ATOMIC_RELAXED);
}
void spurs_poll_kick_counts(long long* marks, long long* taken) { *marks = s_poll_marks; *taken = s_poll_taken; }
