/* rsx_ld_surfkeys.h -- LD_SURF_KEYS and LD_SURF_PROBE_MEMO: the colour surfaces' addresses in one small array, and
 * LD_PSO_SAME's surface probe kept while nothing it reads changed. Include once, from rsx_live_draw.c (g, surface_t,
 * MAX_SURFACES, the register epochs).
 *
 * LD_SURF_KEYS (default on; =0: the scans as they were). Which surface sits at a texture's address was found by
 * reading location and offset out of every surface_t: 22-24 of them in a God of War: Ascension frame, 0xB0 bytes
 * each, one or two cache lines per surface and per unit. s_surf_key holds (location, offset) of every slot in 512
 * bytes; ld_surf_at compares them eight at a time and returns the slots that match as bits. It only names
 * candidates: the four loops that use it (ld_color_written_after, ld_surf_scale_units, ld_fx_units and the texture
 * loop of sink_end_impl) visit the set bits from slot 0 up, as before, with every test they had, so "the first one
 * that fits" is the same surface. With =0 every slot below n_surfaces is a candidate: the old scan.
 * The keys are written wherever a slot gets its address (surface_get_alias, surface_get), in every mode, so the
 * switch may be flipped at any moment. Slots at or above n_surfaces never match.
 *   LD_SURF_KEYS=2         each answer compared with a scan of the surfaces (the scan's is used), and
 *                          ld_surf_scale_units with the one-pass loop; a line every 5 s
 *   LD_SURF_KEYS_STATS=1   the line in mode 1 too
 *   g_ld_surf_keys         the lab's live switch (0, 1, 2)
 *
 * LD_SURF_PROBE_MEMO (default on; =0: worked out at every call). ld_pso_same_surf_probe decodes every sampled unit
 * and looks each one up in the surfaces, once for every reused draw and up to twice for the others. What it reads:
 * the texture and render-target registers (all counted by g_rsx_dsp_bind_epoch), the program's units, g.width and
 * g.height (when the clip size is 0), and address, size and presence of the surfaces, whose every change moves
 * s_surf_shape. While those five stand the last answer stands.
 *   LD_SURF_PROBE_MEMO=2        always worked out, compared with the kept answer; a line every 5 s
 *   LD_SURF_PROBE_MEMO_STATS=1  the line in mode 1 too
 *   g_ld_surf_probe_memo        the lab's live switch (0, 1, 2) */
#ifndef RSX_LD_SURFKEYS_H
#define RSX_LD_SURFKEYS_H
#include <smmintrin.h>

volatile int g_ld_surf_keys = -1;         /* -1: LD_SURF_KEYS not read yet */
volatile int g_ld_surf_probe_memo = -1;   /* -1: LD_SURF_PROBE_MEMO not read yet */

/* A switch's first value: unset or anything else 1, "0" 0, "2" 2. */
static int ld_fpath_env(const char* name)
{
    const char* e = getenv(name);
    return e && e[0] == '0' ? 0 : e && e[0] == '2' ? 2 : 1;
}
static int ld_fpath_stats(const char* name) { const char* e = getenv(name); return e && e[0] == '1'; }
static __declspec(noinline) int ld_fpath_first(volatile int* sw, const char* name) { return *sw = ld_fpath_env(name); }
static inline int ld_surf_keys_mode(void)
{
    const int m = g_ld_surf_keys;
    return __builtin_expect(m < 0, 0) ? ld_fpath_first(&g_ld_surf_keys, "LD_SURF_KEYS") : m;
}

/* The drawing thread's own counters, on cache lines nothing else writes. */
static __attribute__((used, aligned(64))) struct {
    long long asked, matched, scale_asked;            /* ld_surf_at, those with a match, ld_surf_scale_units */
    long long probe_kept, probe_epoch, probe_other;   /* the probe: kept; worked out: registers changed, anything else */
    long long key_chk, key_bad, scale_bad, probe_chk, probe_bad;
    long long pad[5];
} s_sk;

_Static_assert(MAX_SURFACES == 64, "a surface is a bit of a u64");
static __attribute__((aligned(64))) u64 s_surf_key[MAX_SURFACES];
static u32 s_surf_shape = 1;   /* moves with every change of a surface's address, size or presence */

static inline u64 ld_surf_key_of(u32 location, u32 offset) { return ((u64)location << 32) | offset; }
/* Slot `slot` has its address (and size, texture and count) now. */
static void ld_surf_key_set(u32 slot, u32 location, u32 offset)
{
    if (slot < MAX_SURFACES) s_surf_key[slot] = ld_surf_key_of(location, offset);
    s_surf_shape++;
}
static void ld_surf_shape_moved(void) { s_surf_shape++; }   /* a size or texture changed, the address stayed */
static void ld_surf_keys_reset(void)                        /* g was cleared */
{
    for (u32 i = 0; i < MAX_SURFACES; i++) s_surf_key[i] = ~0ull;
    s_surf_shape++;
}

__attribute__((target("sse4.1"))) static inline u64 ld_surf_key_hits(u64 key, u32 n)
{
    const __m128i q = _mm_set1_epi64x((long long)key);
    u64 hits = 0;
    for (u32 i = 0; i < n; i += 8u) {   /* (the array is whole blocks of 8; bits from n up are cut off below) */
        const __m128i* k = (const __m128i*)&s_surf_key[i];
        const __m128 lo = _mm_shuffle_ps(_mm_castsi128_ps(_mm_cmpeq_epi64(q, _mm_load_si128(k))),
                                         _mm_castsi128_ps(_mm_cmpeq_epi64(q, _mm_load_si128(k + 1))), 0x88);
        const __m128 hi = _mm_shuffle_ps(_mm_castsi128_ps(_mm_cmpeq_epi64(q, _mm_load_si128(k + 2))),
                                         _mm_castsi128_ps(_mm_cmpeq_epi64(q, _mm_load_si128(k + 3))), 0x88);
        hits |= (u64)(u32)(_mm_movemask_ps(lo) | (_mm_movemask_ps(hi) << 4)) << i;
    }
    return hits;
}
static __declspec(noinline) u64 ld_surf_at_check(u32 location, u32 offset, u64 hits, u32 n)
{
    u64 scan = 0;
    for (u32 i = 0; i < n; i++)
        if (g.surfaces[i].location == location && g.surfaces[i].offset == offset) scan |= 1ull << i;
    s_sk.key_chk++;
    if (scan != hits && s_sk.key_bad++ < 16)
        fprintf(stderr, "[surf-keys] MISMATCH %lld frame=%u: %u:0x%X, scan %016llX, keys %016llX (%u surfaces)%c", s_sk.key_bad,
                g_ld_frames, location, offset, (unsigned long long)scan, (unsigned long long)hits, n, 10);
    return scan;
}
/* The slots a loop over the surfaces at (location, offset) has to look at, slot i as bit i. */
static u64 ld_surf_at(u32 location, u32 offset)
{
    const u32 n = g.n_surfaces < MAX_SURFACES ? g.n_surfaces : MAX_SURFACES;
    const u64 all = n >= 64u ? ~0ull : (1ull << n) - 1u;
    const int mode = ld_surf_keys_mode();
    if (!mode) return all;
    u64 hits = ld_surf_key_hits(ld_surf_key_of(location, offset), n) & all;
    s_sk.asked++;
    if (__builtin_expect(mode == 2, 0)) hits = ld_surf_at_check(location, offset, hits, n);
    s_sk.matched += hits != 0;
    return hits;
}
#define LD_SURF_BIT(m) ((u32)__builtin_ctzll(m))

/* ld_surf_scale_units with the keys: its loop per unit, over the unit's candidates only. */
static u32 ld_surf_scale_units_1pass(const rsx_dsp_texture* tex16, u32 units, const rsx_dsp_surface* sf, u32 cw, u32 ch, u32 n_rt);
static u32 ld_surf_scale_units_keys(const rsx_dsp_texture* tex16, u32 units, const rsx_dsp_surface* sf, u32 cw, u32 ch, u32 n_rt)
{
    u32 mask = 0;
    s_sk.scale_asked++;
    for (u32 um = units & 0xFFFFu; um; um &= um - 1u) {
        const u32 u = (u32)__builtin_ctz(um);
        const rsx_dsp_texture* t = &tex16[u];
        if (!t->enabled || !t->width || !t->height) continue;
        int is_rt = 0, found = 0;
        for (u32 r = 0; r < n_rt; r++)
            if (sf->color_location[r] == t->location && sf->color_offset[r] == t->offset) is_rt = 1;
        for (u64 sm = ld_surf_at(t->location, t->offset); sm; sm &= sm - 1u) {
            const surface_t* s = &g.surfaces[LD_SURF_BIT(sm)];
            if (!s->tex || s->location != t->location || s->offset != t->offset) continue;
            u32 w = s->w, h = s->h;
            if (is_rt) { if (cw > w) w = cw; if (ch > h) h = ch; }   /* current_surface grows it */
            found = 1;
            if (w != t->width || h != t->height) { mask |= 1u << u; break; }
        }
        if (!found && is_rt && (cw != t->width || ch != t->height)) mask |= 1u << u;
    }
    if (__builtin_expect(g_ld_surf_keys == 2, 0)) {
        const u32 was = ld_surf_scale_units_1pass(tex16, units, sf, cw, ch, n_rt);
        if (was != mask && s_sk.scale_bad++ < 16)
            fprintf(stderr, "[surf-keys] MISMATCH scale units %lld frame=%u: one pass 0x%X, keys 0x%X%c", s_sk.scale_bad,
                    g_ld_frames, was, mask, 10);
        return was;
    }
    return mask;
}

/* LD_SURF_PROBE_MEMO: the last answer of ld_pso_same_surf_probe and what it was made from. */
static struct { int valid; unsigned epoch; u32 units, shape, w, h, kept; } s_spm;
/* 0: work it out; 1: *kept is the answer; 2: work it out and compare (ld_spm_note). */
static int ld_spm_ask(u32 units, u32* kept)
{
    int mode = g_ld_surf_probe_memo;
    if (__builtin_expect(mode < 0, 0)) mode = ld_fpath_first(&g_ld_surf_probe_memo, "LD_SURF_PROBE_MEMO");
    if (!mode || !s_spm.valid) return 0;
    if (s_spm.epoch != g_rsx_dsp_bind_epoch) { s_sk.probe_epoch++; return 0; }
    if (s_spm.units != units || s_spm.shape != s_surf_shape || s_spm.w != g.width || s_spm.h != g.height) {
        s_sk.probe_other++; return 0;
    }
    s_sk.probe_kept++;
    *kept = s_spm.kept;
    return mode == 2 ? 2 : 1;
}
static u32 ld_spm_note(int asked, u32 units, u32 kept, u32 now)
{
    if (__builtin_expect(asked == 2, 0)) {
        s_sk.probe_chk++;
        if (now != kept && s_sk.probe_bad++ < 16)
            fprintf(stderr, "[surf-probe] MISMATCH %lld frame=%u: units 0x%X, kept 0x%X, now 0x%X%c", s_sk.probe_bad,
                    g_ld_frames, units, kept, now, 10);
    }
    s_spm.valid = rsx_dsp_pso_epoch_on != 0;   /* before that nothing counts the registers' changes */
    s_spm.epoch = g_rsx_dsp_bind_epoch; s_spm.units = units; s_spm.shape = s_surf_shape;
    s_spm.w = g.width; s_spm.h = g.height; s_spm.kept = now;
    return now;
}

/* At a present: the two lines, when 5 s have passed (now: GetTickCount64). */
static void ld_surfkeys_present(unsigned long long now)
{
    static int st_k = -1, st_p;
    static unsigned long long t5;
    static long long l_key_bad, l_scale_bad, l_probe_bad;
    if (st_k < 0) { st_k = ld_fpath_stats("LD_SURF_KEYS_STATS"); st_p = ld_fpath_stats("LD_SURF_PROBE_MEMO_STATS"); t5 = now; }
    if (now - t5 < 5000ull) return;
    t5 = now;
    if (st_k || g_ld_surf_keys == 2 || s_sk.key_bad != l_key_bad || s_sk.scale_bad != l_scale_bad)
        fprintf(stderr, "[surf-keys] per 5s: mode %d, addresses looked up %lld (a surface at %lld), scale units %lld; "
                        "check total %lld, mismatches %lld, scale mismatches %lld; %u surfaces%c",
                g_ld_surf_keys, s_sk.asked, s_sk.matched, s_sk.scale_asked, s_sk.key_chk, s_sk.key_bad, s_sk.scale_bad,
                g.n_surfaces, 10);
    if (st_p || g_ld_surf_probe_memo == 2 || s_sk.probe_bad != l_probe_bad)
        fprintf(stderr, "[surf-probe] per 5s: mode %d, answers kept %lld, worked out: registers changed %lld, surfaces / units "
                        "changed %lld; check total %lld, mismatches %lld%c",
                g_ld_surf_probe_memo, s_sk.probe_kept, s_sk.probe_epoch, s_sk.probe_other, s_sk.probe_chk, s_sk.probe_bad, 10);
    l_key_bad = s_sk.key_bad; l_scale_bad = s_sk.scale_bad; l_probe_bad = s_sk.probe_bad;
    s_sk.asked = s_sk.matched = s_sk.scale_asked = s_sk.probe_kept = s_sk.probe_epoch = s_sk.probe_other = 0;
}
#endif /* RSX_LD_SURFKEYS_H */
