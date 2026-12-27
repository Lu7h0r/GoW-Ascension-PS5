/*
 * ps3recomp - LD_TEX_SWATCH: the renderer's side of the software write watch for textures in RSX local memory
 *
 * Included by rsx_live_draw.c after LD_TEX_WATCH; needs texcache_t, texture_source_span, guest_ptr, g_ld_frames.
 *
 * On a host without a page write watch (ld_dirty_enabled() 0: the PS4 and PS5) a cached texture is hashed every
 * LD_TEX_HASH_EVERY frames to see whether the game rewrote it. In God of War: Ascension that is ~42 hashes of ~500 KB
 * a frame, nearly all of textures nobody touched. The guest's stores already test one bit per 128-byte line
 * (g_spu_coh_bitmap, spu_coherency.c) to find SPU reservations, and no SPU reserves lines in RSX local memory: there
 * the renderer sets the bits of a texture's lines, and a store to one of them takes the bits of its whole 8 KB block
 * off, after its data is in memory. A texture whose bits are all still set was not written, and its hash is skipped
 * at the same frame it would have been made in. Writers that go through host pointers report themselves (tex_swatch.h).
 *
 * What makes a skip safe:
 * - Only the bits are shared. Everything here (which bits were set, how often a block was found written, when it was
 *   last marked) belongs to the thread that walks the command stream.
 * - A store tests the bit first and stores later, so one that tested just before the renderer set the bit lands
 *   unseen. A hash therefore becomes the baseline of later skips only when every line of the texture was already
 *   marked LD_TSW_GRACE_MS before it was made; until then the texture is hashed as before. The time is kept per
 *   block, not per check: another texture that shares a block may have marked it a moment ago.
 * - A block found written counts up (s_tsw_seen) before it is marked again, so a texture whose shared block another
 *   texture's check has marked again still sees the sum of its blocks change.
 * - LD_TEX_SWATCH_AUDIT (128): every watched texture is hashed all the same once in that many frames, spread over
 *   the frames by its entry. A change the watch did not see is decoded then (a missed writer shows for 128 frames at
 *   most in a texture drawn every frame, 256 in any other), counted and named in the log, and its blocks are not
 *   watched again; after LD_TSW_MISS_MAX of them the watch switches itself off for the session.
 * - Main-memory textures (location 1) stay on the hash: their offsets move with the IO map, and SPUs do reserve lines
 *   there. A texture that changed in the last 60 frames is hashed every frame as before and not marked.
 *
 * LD_TEX_SWATCH=0: every check hashes, as before; 1 (default); 2: every skip hashes anyway and the answers are
 * compared (the decisions are then those of 0). [tex-swatch] per 5 s: always with 2 or LD_TEX_SWATCH_STATS=1, else
 * only when a write was missed. g_ld_tex_swatch may be changed at any moment: marks left behind cost their writers
 * one slow store each, and a texture's baseline is judged by the same bits and counts whenever it is used again.
 * v01.07, LD_TEX_READ_KB=<KB a frame> (default 512; 0: as before): a texture that was just decoded, moved or found written
 * was hashed again in every one of its next frames until its marks were LD_TSW_GRACE_MS old, once more as its baseline, and
 * then whole once in LD_TEX_SWATCH_AUDIT frames (10 MB in one frame for a 2048x4096 one): 9 MB of hashes in the slow frames of
 * an area that moves its textures about, and not one of them ever found a change. Now a hash made with the marks in place is
 * enough to skip on ("held"): what it can miss is a store that was tested before the marking and landed after the hash. The
 * hash that proves it, and the audit, are made in the background by the walker itself, up to so many KB a frame (ld_tsr_frame),
 * proofs first; a texture written meanwhile drops out, one that differs is decoded again at its next bind. Live: "sw texread".
 * Bench on the PC (340 still textures of 512 KB, 42.5 due a frame): a frame's checks 1.38 -> 0.09 ms, nearly all of
 * what is left the slow re-check. A writer pays ~0.05-0.2 us for the first store into a marked 8 KB block.
 */
#define TSW_LO 0xC0000000u
#define TSW_BLOCKS (1u << 15)       /* 8 KB blocks (64 lines, one 64-bit word of the map) in the 256 MB window */
#define LD_TSW_GRACE_MS 100         /* a guest thread interrupted between its test and its store is back by then */
#define LD_TSW_MISS_MAX 8
#define TSW_NEVER 0xFFFFFFFFu       /* s_tsw_when: a write to this block was missed; not watched any more */
extern unsigned char g_spu_coh_bitmap[];
extern int g_spu_coh_armed;
extern volatile uint32_t g_tsw_resv;                /* spu_coherency.c: an SPU reserved a line in RSX local memory */
extern volatile unsigned long long g_tsw_cleared;
unsigned long long ps3_qpc_us(void);
volatile int g_ld_tex_swatch = -1;                  /* -1: not read yet; 0, 1, 2 as LD_TEX_SWATCH */
static int s_tsw_ready, s_tsw_off, s_tsw_audit = 128, s_tsw_stats;
static u64 s_tsw_mine[TSW_BLOCKS];                  /* the lines marked here and not found written since */
static u32 s_tsw_seen[TSW_BLOCKS];                  /* how often some of them were */
static u32 s_tsw_when[TSW_BLOCKS];                  /* ms: when lines of it were last marked */
/* The walker's counters, on cache lines of their own. */
static struct {
    char pad0[64];
    long long skipped, young, base, written, same, audited, verified, missed, late, outside, blocks;
    long long held, proved, reread, dropped, readb;   /* LD_TEX_READ_KB */
    u32 frame, ms;
    char pad1[64];
} s_tswc __attribute__((used, aligned(64)));

/* ld_tsw_check's answer: asked (always set), all lines still marked, all marks old enough, nothing written since the
 * baseline, written since the baseline. */
enum { TSW_ASKED = 1, TSW_FULL = 2, TSW_TRUST = 4, TSW_CLEAN = 8, TSW_WROTE = 16 };

/* LD_TEX_READ_KB: textures waiting to be read in the background; [0] proofs, [1] audits. */
volatile int g_ld_tex_read_kb = -1;
#define TSR_Q 1024u
typedef struct { u64 hash; u32 i, offset, span, o, n, sum; } tsr_rec;
static struct { tsr_rec q[2][TSR_Q]; u32 head[2], tail[2]; tsr_rec now; int on, audit; u32 at; u64 lane[16]; } s_tsr;

static int ld_tsw_mode_slow(void)
{
    if (!s_tsw_ready) {
        const char* e = getenv("LD_TEX_SWATCH");
        int on = e && *e ? atoi(e) : 1;
        if (on < 0 || on > 2) on = 1;
        e = getenv("LD_TEX_HASH_EVERY");
        const int hev = e && atoi(e) > 1 ? atoi(e) : 1;
        e = getenv("LD_TEX_SWATCH_AUDIT");
        if (e && *e) s_tsw_audit = atoi(e);
        if (s_tsw_audit < 0) s_tsw_audit = 0;
        s_tsw_audit = (s_tsw_audit + hev - 1) / hev * hev;   /* its frames must be ones the entry is checked in */
        e = getenv("LD_TEX_SWATCH_STATS");
        s_tsw_stats = e && *e == '1';
        e = getenv("PPU_VEC_COH");
        if (e && *e == '0') s_tsw_off = 1;   /* vector stores then do not report (ppu_loader.cpp vm_st_raw_slow) */
        if (g_ld_tex_swatch < 0) g_ld_tex_swatch = on;
        if (g_ld_tex_read_kb < 0) { e = getenv("LD_TEX_READ_KB"); g_ld_tex_read_kb = e && *e ? atoi(e) : 512; }
        if (g_ld_tex_read_kb < 0 || !ld_tex_hash2()) g_ld_tex_read_kb = 0;   /* reads in parts what LD_TEX_HASH2 hashes */
        s_tsw_ready = 1;
        fprintf(stderr, "[tex-swatch] LD_TEX_SWATCH %d%s: textures in RSX local memory are hashed again only when "
                        "written; every one all the same once in %d frames (0: never), up to %d KB a frame (0: whole)%c", g_ld_tex_swatch,
                s_tsw_off ? " (off: PPU_VEC_COH=0)" : g_ld_tex_swatch == 2 ? " (verify)" : "", s_tsw_audit, g_ld_tex_read_kb, 10);
    }
    if (g_tsw_resv && !s_tsw_off) {
        s_tsw_off = 1;
        fprintf(stderr, "[tex-swatch] OFF: an SPU reserved the line 0x%08X in RSX local memory%c", g_tsw_resv, 10);
    }
    return s_tsw_off ? 0 : g_ld_tex_swatch;
}
static inline int ld_tsw_mode(void)
{
    const int m = g_ld_tex_swatch;
    if (m == 0) return 0;
    return m < 0 || !s_tsw_ready || s_tsw_off || g_tsw_resv ? ld_tsw_mode_slow() : m;
}

/* What to watch for the texture, as [*o, *o + *n) of RSX local memory: its bytes, and the 7 before them, so the line
 * before an aligned texture too. The out-of-line scalar stores (VM_WRITE_COH) ask for the mark of their first line only,
 * and an unaligned one may begin there and end in the texture. (Between two lines of the texture either one's mark will
 * do.) 0: not in local memory, never watched. */
static int ld_tsw_range(const rsx_dsp_texture* t, u32* o, u32* n)
{
    extern uint8_t* vm_base;
    const u32 span = t->location == 0u ? texture_source_span(t) : 0u;
    const u8* p = span ? guest_ptr(t->location, t->offset, span) : NULL;
    if (!p || !vm_base || p < vm_base + TSW_LO) return 0;
    const u64 at = (u64)(p - vm_base) - TSW_LO;
    if (at + span > 0x10000000ull) return 0;
    *o = at > 7u ? (u32)at - 7u : 0u;
    *n = (u32)at + span - *o;
    return 1;
}
static u64* ld_tsw_map(void) { return (u64*)(void*)(g_spu_coh_bitmap + (TSW_LO >> 10)); }
/* Lines of [o, o + n) that are not marked, in any block. */
static u64 ld_tsw_gone(const u64* map, u32 b0, u32 b1, u64 m0, u64 m1)
{
    if (b0 == b1) return m0 & m1 & ~__atomic_load_n(map + b0, __ATOMIC_RELAXED);
    u64 all = ~0ull;
    for (u32 b = b0 + 1u; b < b1; b++) all &= __atomic_load_n(map + b, __ATOMIC_RELAXED);
    return ~all | (m0 & ~__atomic_load_n(map + b0, __ATOMIC_RELAXED)) | (m1 & ~__atomic_load_n(map + b1, __ATOMIC_RELAXED));
}
/* Marks what is not marked of [o, o + n). TSW_FULL: all of it still was; *sum: its blocks' written counts. */
static u32 ld_tsw_sync(u32 o, u32 n, u32* sum)
{
    u64* const map = ld_tsw_map();
    const u32 l0 = o >> 7, l1 = (o + n - 1u) >> 7, b0 = l0 >> 6, b1 = l1 >> 6;
    const u64 m0 = ~0ull << (l0 & 63u), m1 = ~0ull >> (63u - (l1 & 63u));
    u32 r = TSW_FULL, s = 0;
    if (ld_tsw_gone(map, b0, b1, m0, m1)) {
        r = 0;
        if (!g_spu_coh_armed) g_spu_coh_armed = 1;   /* spu_coh_is_reserved and the SPUs' DMA look at the map only then */
        const u32 now = (u32)(ps3_qpc_us() / 1000u);
        for (u32 b = b0; b <= b1; b++) {
            const u64 want = (b == b0 ? m0 : ~0ull) & (b == b1 ? m1 : ~0ull);
            const u64 cur = __atomic_load_n(map + b, __ATOMIC_RELAXED);
            if (s_tsw_mine[b] & ~cur) { s_tsw_mine[b] &= cur; s_tsw_seen[b]++; }
            if (!(want & ~cur) || s_tsw_when[b] == TSW_NEVER) continue;
            __atomic_fetch_or(map + b, want & ~cur, __ATOMIC_SEQ_CST);
            s_tsw_mine[b] |= want & ~cur;
            s_tsw_when[b] = now == TSW_NEVER ? 0u : now;
            s_tswc.blocks++;
        }
    }
    for (u32 b = b0; b <= b1; b++) s += s_tsw_seen[b];
    *sum = s;
    return r;
}
/* Were all blocks of [o, o + n) last marked long enough ago? */
static int ld_tsw_old(u32 o, u32 n)
{
    if (s_tswc.frame != g_ld_frames || !s_tswc.ms) { s_tswc.frame = g_ld_frames; s_tswc.ms = (u32)(ps3_qpc_us() / 1000u); }
    for (u32 b = o >> 13; b <= (o + n - 1u) >> 13; b++)
        if (s_tsw_when[b] == TSW_NEVER || (int32_t)(s_tswc.ms - s_tsw_when[b]) < LD_TSW_GRACE_MS) return 0;
    return 1;
}

static void ld_tsr_add(texcache_t* e, const rsx_dsp_texture* t, u32 i, u32 o, u32 n, u32 sum, int audit)
{
    if (e->sw_queued) return;
    if (s_tsr.tail[audit] - s_tsr.head[audit] >= TSR_Q) return;   /* its turn comes again */
    tsr_rec* r = &s_tsr.q[audit][s_tsr.tail[audit]++ % TSR_Q];
    r->hash = e->content_hash; r->i = i; r->offset = t->offset; r->span = texture_source_span(t); r->o = o; r->n = n; r->sum = sum;
    e->sw_queued = 1;
}
/* texture_srv_slot: entry i is due for its check. Skips it (last_hash_frame is then this frame) when nothing wrote
 * the texture since its baseline, else returns what ld_tsw_hashed needs to know about the hash made now. */
static u32 ld_tsw_check(texcache_t* e, const rsx_dsp_texture* t, u32 i, int mode, u32* sum)
{
    u32 o, n;
    if (!ld_tsw_range(t, &o, &n)) { s_tswc.outside++; return 0; }
    u32 r = ld_tsw_sync(o, n, sum);
    if (g_ld_tex_read_kb > 0) {
        if ((r & TSW_FULL) && (e->sw_ok || e->sw_held) && e->sw_sum == *sum) {
            const int old = e->sw_ok || ld_tsw_old(o, n);
            if (mode != 1) { s_tswc.verified++; return TSW_ASKED | TSW_FULL | TSW_CLEAN | (old ? TSW_TRUST : 0u); }
            if (!e->sw_ok) { s_tswc.held++; if (old) ld_tsr_add(e, t, i, o, n, *sum, 0); }
            else if (s_tsw_audit && g_ld_frames - e->sw_frame >= (u32)s_tsw_audit) ld_tsr_add(e, t, i, o, n, *sum, 1);
            e->last_hash_frame = g_ld_frames;
            g_ld_tex_hash_skipped++;
            s_tswc.skipped++;
            return 0;
        }
    } else
    if ((r & TSW_FULL) && e->sw_ok && e->sw_sum == *sum) {
        const int audit = s_tsw_audit && ((g_ld_frames + i) % (u32)s_tsw_audit == 0u ||
                                          g_ld_frames - e->sw_frame >= 2u * (u32)s_tsw_audit);
        if (mode == 1 && !audit) {
            e->last_hash_frame = g_ld_frames;
            g_ld_tex_hash_skipped++;
            s_tswc.skipped++;
            return 0;
        }
        if (mode == 1) s_tswc.audited++; else s_tswc.verified++;
        return TSW_ASKED | TSW_FULL | TSW_CLEAN | TSW_TRUST;
    }
    if ((r & TSW_FULL) && ld_tsw_old(o, n)) r |= TSW_TRUST;
    if (e->sw_ok) { s_tswc.written++; r |= TSW_WROTE; }
    else if (r & TSW_TRUST) s_tswc.base++;
    else s_tswc.young++;
    return r | TSW_ASKED;
}
/* A changed texture whose lines are all still marked: a store missed, or one on its way to taking the marks off? */
static int ld_tsw_late(u32 o, u32 n)
{
    const u32 l0 = o >> 7, l1 = (o + n - 1u) >> 7;
    const unsigned long long t0 = ps3_qpc_us();
    do {
        if (ld_tsw_gone(ld_tsw_map(), l0 >> 6, l1 >> 6, ~0ull << (l0 & 63u), ~0ull >> (63u - (l1 & 63u)))) return 1;
        YieldProcessor();
    } while (ps3_qpc_us() - t0 < 200u);
    return 0;
}
/* The texture [o, o + n) changed and no write was seen. */
static void ld_tsw_missed(const texcache_t* e, u32 span, u32 o, u32 n, int mode)
{
    s_tswc.missed++;
    if (s_tswc.missed <= 24)
        fprintf(stderr, "[tex-swatch] MISSED: frame %u: 0:0x%08X fmt 0x%02X %ux%u span %u changed since frame %u with no "
                        "write seen%s%c", g_ld_frames, e->offset, e->format & 0xFF, e->width, e->height, span, e->sw_frame,
                e->sw_ok ? "" : " (held)", 10);
    if (mode != 1) return;
    for (u32 b = o >> 13; b <= (o + n - 1u) >> 13; b++) { s_tsw_when[b] = TSW_NEVER; s_tsw_seen[b]++; }
    if (s_tswc.missed >= LD_TSW_MISS_MAX && !s_tsw_off) {
        s_tsw_off = 1;
        fprintf(stderr, "[tex-swatch] OFF for this session after %lld missed writes: textures are hashed as with "
                        "LD_TEX_SWATCH=0%c", s_tswc.missed, 10);
    }
}
/* The hash is made and the entry still holds the old content: is this what the watch said? Returns r, without
 * TSW_TRUST when the hash may not be a baseline. */
static u32 ld_tsw_hashed(const texcache_t* e, const rsx_dsp_texture* t, u32 r, int mode, int readable, u64 hash)
{
    if (!readable) return r & ~(u32)TSW_TRUST;
    if (hash == e->content_hash) { if (r & TSW_WROTE) s_tswc.same++; return r; }
    if (!(r & TSW_CLEAN)) return r;
    r &= ~(u32)TSW_TRUST;
    u32 o, n;
    if (!ld_tsw_range(t, &o, &n) || ld_tsw_late(o, n)) { s_tswc.late++; return r; }
    ld_tsw_missed(e, texture_source_span(t), o, n, mode);
    return r;
}
/* A new texture, before its first hash and decode: marked early, so that its first check may already count. */
static void ld_tsw_new(const rsx_dsp_texture* t, texcache_t* e)
{
    u32 o, n, sum;
    if (t->location == 0u && ld_tsw_mode() && ld_tsw_range(t, &o, &n)) {
        (void)ld_tsw_sync(o, n, &sum);
        e->sw_held = 1; e->sw_sum = sum; e->sw_frame = g_ld_frames;   /* LD_TEX_READ_KB: hashed next, by the caller */
    }
}
/* LD_TEX_READ_KB, once a frame: the background's hashes, so many bytes further. */
static int ld_tsr_same(const tsr_rec* r)   /* still the content that was asked about, and nothing written since? */
{
    if (r->i >= g.n_textures) return 0;
    const texcache_t* e = &g.textures[r->i];
    if (!e->tex || e->location != 0u || e->offset != r->offset || e->content_hash != r->hash || !(e->sw_ok || e->sw_held) || e->sw_sum != r->sum) return 0;
    const u32 l0 = r->o >> 7, l1 = (r->o + r->n - 1u) >> 7;
    if (ld_tsw_gone(ld_tsw_map(), l0 >> 6, l1 >> 6, ~0ull << (l0 & 63u), ~0ull >> (63u - (l1 & 63u)))) return 0;
    u32 s = 0;
    for (u32 b = l0 >> 6; b <= l1 >> 6; b++) s += s_tsw_seen[b];
    return s == r->sum;
}
static void ld_tsr_frame(void)
{
    if (g_ld_tex_read_kb <= 0 || !s_tsw_ready || s_tsw_off || g_ld_tex_swatch != 1) return;
    extern uint8_t* vm_base;
    if (s_tsr.on && !ld_tsr_same(&s_tsr.now)) { s_tsr.on = 0; s_tswc.dropped++; }   /* written since the last frame: no use reading on */
    for (u64 left = (u64)(u32)g_ld_tex_read_kb << 10; left;) {
        tsr_rec* const r = &s_tsr.now;
        if (!s_tsr.on) {
            const int first = (g_ld_frames & 3u) == 0u;   /* every fourth frame an audit goes before the proofs */
            const int a = s_tsr.head[first] != s_tsr.tail[first] ? first : !first;
            if (s_tsr.head[a] == s_tsr.tail[a]) return;
            *r = s_tsr.q[a][s_tsr.head[a]++ % TSR_Q];
            if (r->i < g.n_textures) g.textures[r->i].sw_queued = 0;
            if (!ld_tsr_same(r)) { s_tswc.dropped++; left -= left < 256u ? left : 256u; continue; }
            s_tsr.on = 1; s_tsr.audit = a; s_tsr.at = 0;
            memcpy(s_tsr.lane, ld_th2_seed, sizeof s_tsr.lane);
        }
        const u8* src = guest_ptr(0u, r->offset, r->span);
        if (!src || src < vm_base + TSW_LO) { s_tsr.on = 0; continue; }
        const u32 whole = r->span & ~127u;
        u64 k = whole - s_tsr.at;
        if (k > left) k = left & ~127ull;
        if (k) { ld_th2_part(s_tsr.lane, src + s_tsr.at, (u32)k); s_tsr.at += (u32)k; s_tswc.readb += (long long)k; }
        left -= k ? k : left < 128u ? left : 128u;
        if (s_tsr.at < whole) continue;
        s_tsr.on = 0;
        const u64 h = ld_th2_end(s_tsr.lane, src, whole, r->span);
        if (!ld_tsr_same(r)) { s_tswc.dropped++; continue; }   /* written meanwhile: its next bind sees that */
        texcache_t* const e = &g.textures[r->i];
        if (h == r->hash) { if (s_tsr.audit) s_tswc.reread++; else s_tswc.proved++; e->sw_ok = 1; e->sw_frame = g_ld_frames; continue; }
        if (ld_tsw_late(r->o, r->n)) s_tswc.late++; else ld_tsw_missed(e, r->span, r->o, r->n, 1);
        e->sw_ok = e->sw_held = 0;   /* hashed at its next bind, and decoded */
    }
}
/* Every 5 s, beside [tex-watch]. */
static void ld_tsw_window(void)
{
    static long long l[10];
    static unsigned long long lc;
    const long long v[10] = { s_tswc.skipped, s_tswc.young, s_tswc.base, s_tswc.written, s_tswc.same, s_tswc.audited,
                              s_tswc.verified, s_tswc.missed, s_tswc.late, s_tswc.blocks };
    const unsigned long long c = g_tsw_cleared;
    if (s_tsw_ready && (s_tsw_stats || g_ld_tex_swatch == 2 || v[7] != l[7]))
        fprintf(stderr, "[tex-swatch] per 5s: skipped %lld; hashed: marked just now %lld, first baseline %lld, written %lld "
                        "(%lld with the same bytes), audit %lld, verify %lld; MISSED %lld (%lld in all), late %lld; blocks "
                        "marked %lld, written %lld; outside local memory %lld in all%s%c",
                v[0] - l[0], v[1] - l[1], v[2] - l[2], v[3] - l[3], v[4] - l[4], v[5] - l[5], v[6] - l[6], v[7] - l[7],
                v[7], v[8] - l[8], v[9] - l[9], (long long)(c - lc), s_tswc.outside, s_tsw_off ? "; OFF" : "", 10);
    memcpy(l, v, sizeof l);
    lc = c;
    { static long long k[5]; const long long w[5] = { s_tswc.held, s_tswc.proved, s_tswc.reread, s_tswc.dropped, s_tswc.readb };
      if (s_tsw_ready && s_tsw_stats)
          fprintf(stderr, "[tex-read] per 5s: held %lld binds; read in the background %lld KB: proved %lld, audited %lld, dropped %lld; "
                          "waiting %u + %u%c", w[0] - k[0], (w[4] - k[4]) >> 10, w[1] - k[1], w[2] - k[2], w[3] - k[3],
                  s_tsr.tail[0] - s_tsr.head[0], s_tsr.tail[1] - s_tsr.head[1], 10);
      memcpy(k, w, sizeof k); }
}
