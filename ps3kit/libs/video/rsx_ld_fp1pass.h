/* rsx_ld_fp1pass.h -- LD_FP_1PASS: a fragment program new to its address, read once. Include once, from
 * rsx_live_draw.c, after ld_fps_put (the memo entries, the table of kept analyses, the DRAWOPT switches).
 *
 * God of War: Ascension writes every object's fragment program, its inline constants patched in, to a new address, so
 * nearly every draw that asks get_pso_full or DRAWOPT_PSO's memo for a pipeline brings a program the address memo
 * misses. The bytes were then walked seven times: rsx_fp_program_size and the copy (both over guest memory),
 * wf_fps_key, rsx_fp_same_instructions, rsx_fp_collect_constants_used, ld_pso_same_take's ld_fp_memo_find (guest
 * memory again) and ld_psc_put's ld_fps_entry (rsx_fp_same_instructions again).
 *
 * ld_fp1_scan does it in one: each 16-byte slot is loaded from guest memory ONCE, and the copy, the key, the length
 * and the constants all come from that load. (The SPU jobs patch constants while the program is read: what the entry
 * holds is one set of bytes, whatever they were, and every value kept with it belongs to them.) It also writes the
 * program with its constant slots zeroed; the table of kept analyses (s_fps) holds that image, so "the same
 * instructions" is one plain comparison instead of a walk. The entry remembers the table entry it matched (fe, with its
 * generation: it moves when that entry takes another program), so ld_fps_entry does not look again; and
 * ld_pso_same_take takes the entry get_pso_full just used instead of comparing the guest's bytes with it once more:
 * whoever uses that record later compares them then (ld_pso_same_check -> ld_fp_memo_find, which stays exact).
 * The fetches per unit LD_FX_BOX asks for (rsx_fp_texture_taps) are kept with the other analyses.
 *
 * The old path stands complete and runs, counted by reason, when
 *  - the 64 KB from the program's start are not all mapped (the walk may read that far),
 *  - no instruction in them has the END bit, or the last one's constant lies past them,
 *  - a branch carries a CONST source (the walkers of rsx_fp_decompiler.c disagree about the slot after it, and
 *    rsx_fp_same_instructions says "different"),
 *  - more constants than RSX_FP_MAX_INLINE_CONSTANTS,
 *  - no memory for the copy,
 *  - DRAWOPT_FPM, LD_PSO_MEMO or WF_FPSK is off (the key is wf_fps_key's).
 *   LD_FP_1PASS=0         the old path (default on)
 *   LD_FP_1PASS=2         every program scanned is also given to the old functions (on the same copy) and everything
 *                         compared: length, key, constants, non-finite count, same instructions or not, units, WPOS,
 *                         expanded units, alias hazards, fetches per unit; a difference sends the draw the old way.
 *                         A line every 5 s
 *   LD_FP_1PASS_STATS=1   the line in mode 1 too (without it only when a check failed or memory ran out)
 *   g_ld_fp1              the lab's live switch (0, 1, 2), at any moment: an entry made by either path serves both */
#ifndef RSX_LD_FP1PASS_H
#define RSX_LD_FP1PASS_H

static __attribute__((used, aligned(64))) struct {   /* the drawing thread's own */
    long long scanned, bytes, kept, analysed;   /* programs, their bytes, analyses found, made */
    long long record, taps_kept;                /* ld_pso_same_take without a comparison; fetch counts found */
    long long no_gate, no_map, no_end, no_room, odd, no_mem;   /* the old way instead, why */
    long long grown, checked, bad, imaged;      /* buffers grown; checked, different; table entries turned to images */
} s_fp1;
static ld_fp_memo_t* s_fp1_cur;   /* the entry get_pso_full works with (NULL: the old path's) */

enum { FP1_OK, FP1_SHORT, FP1_ODD, FP1_MANY };
typedef struct { u32 size, n; u64 key; unsigned long long nonfinite; } ld_fp1_scan_t;
/* The program at uc, at most max bytes (a multiple of 16) of it: its copy into dst, the same with zeroed constants into
 * img (both max bytes long), its constants as rsx_fp_collect_constants_used stores them into k (max / 32 of them).
 * FP1_SHORT: it does not end within max. */
__attribute__((target("sse4.2"))) static int ld_fp1_scan(const u8* uc, u32 max, u8* dst, u8* img, u32 (*k)[4],
                                                         ld_fp1_scan_t* o)
{
    const __m128i zero = _mm_setzero_si128();
    const __m128i t_mask = _mm_setr_epi8(0, 0, 0, 0, 0, 3, 0, 0, 0, 3, 0, 0, 0, 3, 0, 0);   /* the sources' type bits */
    const __m128i t_const = _mm_setr_epi8(-1, -1, -1, -1, -1, 2, -1, -1, -1, 2, -1, -1, -1, 2, -1, -1);
    const __m128i swap = _mm_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);   /* rsx_fp_read_word x 4 */
    const __m128i abs_mask = _mm_set1_epi32(0x7FFFFFFF);
    const float lim_f = 3.0e38f;   /* rsx_fp_sanitize_constant_word's bound; its bits order like the values */
    int lim_i; memcpy(&lim_i, &lim_f, 4);
    const __m128i lim = _mm_set1_epi32(lim_i);
    u32 a = 0x46505331u, b = 0x9E3779B1u, off = 0, ni = 0, nc = 0;   /* wf_fps_key */
    unsigned long long nf = 0;
    while (off + 16u <= max) {
        const __m128i v = *(const volatile __m128i_u*)(uc + off);   /* one load: SPUs write here */
        _mm_storeu_si128((__m128i*)(dst + off), v);
        _mm_storeu_si128((__m128i*)(img + off), v);
        a = (u32)_mm_crc32_u64(a, (unsigned long long)_mm_cvtsi128_si64(v));
        b = (u32)_mm_crc32_u64(b, (unsigned long long)_mm_cvtsi128_si64(_mm_unpackhi_epi64(v, v)));
        const u32 end = (u32)_mm_cvtsi128_si32(v) & 0x100u;                                    /* FP_END */
        const int con = _mm_movemask_epi8(_mm_cmpeq_epi8(_mm_and_si128(v, t_mask), t_const));  /* a CONST source */
        ni++; off += 16u;
        if (con) {
            if (_mm_movemask_epi8(v) & (1 << 10)) return FP1_ODD;                              /* FP_BRANCH */
            if (off + 16u > max) return FP1_SHORT;
            if (nc >= RSX_FP_MAX_INLINE_CONSTANTS) return FP1_MANY;
            const __m128i c = *(const volatile __m128i_u*)(uc + off);   /* one load */
            _mm_storeu_si128((__m128i*)(dst + off), c);
            _mm_storeu_si128((__m128i*)(img + off), zero);
            const __m128i w = _mm_shuffle_epi8(c, swap);
            const __m128i bad = _mm_cmpgt_epi32(_mm_and_si128(w, abs_mask), lim);   /* NaN, infinite, too large: 0 */
            const int bm = _mm_movemask_ps(_mm_castsi128_ps(bad));
            if (__builtin_expect(bm, 0)) nf += (unsigned)__builtin_popcount((unsigned)bm);
            _mm_storeu_si128((__m128i*)k[nc], _mm_andnot_si128(bad, w));
            nc++; off += 16u;
        }
        if (end) {
            a = (u32)_mm_crc32_u32(a, ni); b = (u32)_mm_crc32_u32(b, nc);
            o->key = ((u64)a << 32) | b; o->size = off; o->n = nc; o->nonfinite = nf;
            return FP1_OK;
        }
    }
    return FP1_SHORT;
}

/* Room for a program of max bytes in e, constants included. */
static int ld_fp1_room(ld_fp_memo_t* e, u32 max)
{
    if (e->cap < max) {
        u8* nb = (u8*)realloc(e->bytes, max);
        if (!nb) return 0;
        e->bytes = nb; e->cap = max; s_fp1.grown++;
    }
    if (e->constants_cap < max / 32u) {
        u32 (*nc)[4] = (u32 (*)[4])realloc(e->constants, (size_t)(max / 32u) * 16u);
        if (!nc) return 0;
        e->constants = nc; e->constants_cap = max / 32u; s_fp1.grown++;
    }
    return 1;
}

/* LD_FP_1PASS=2: the old functions on the entry's own copy. 1: all the same. */
static __declspec(noinline) int ld_fp1_check(ld_fp_memo_t* f, int hit)
{
    static rsx_fp_constant_block cb;
    const u8* b = f->bytes; const u32 n = f->size;
    char what[200]; int wn = 0; what[0] = 0;
#define FP1_CMP(ok, name) if (!(ok)) wn += snprintf(what + wn, sizeof what - (size_t)wn, " %s", name)
    FP1_CMP(rsx_fp_program_size(b, n) == n, "size");
    FP1_CMP((wf_fps_key(b, n) | 1u) == f->fps_key, "key");
    const unsigned long long nf0 = g_rsx_fp_nonfinite_constants;
    const int nc = rsx_fp_collect_constants_used(b, n, &cb);
    const unsigned long long added = g_rsx_fp_nonfinite_constants - nf0;
    g_rsx_fp_nonfinite_constants = nf0;
    FP1_CMP(nc >= 0 && (u32)nc == f->n_constants && !memcmp(cb.values, f->constants, (size_t)(u32)nc * 16u), "constants");
    FP1_CMP(added == f->nonfinite, "nonfinite");
    /* the table: what the old walk finds there is this entry, with these instructions */
    ld_fps_t* const fe = f->fe; f->fe = NULL;
    FP1_CMP(ld_fps_entry(f) == fe, "entry");
    f->fe = fe;
    FP1_CMP(!fe || rsx_fp_same_instructions(b, fe->bytes, n), "instructions");
    FP1_CMP(rsx_fp_texture_units(b, n) == f->units, "units");
    FP1_CMP(rsx_fp_uses_wpos(b, n) == f->uses_wpos, "wpos");
    FP1_CMP(rsx_fp_texture_exp_units(b, n) == f->exp_units, "exp_units");
    FP1_CMP(rsx_fp_alias_hazards(b, n) == f->alias, "alias");
    FP1_CMP(!f->sh_valid || rsx_fp_structural_hash(b, n, f->sh_seed) == f->sh_hash, "structural_hash");
    FP1_CMP(!f->gm_valid || rsx_fp_texture_gamma_units(b, n, f->gm_masks) == f->gm_units, "gamma_units");
    if (fe && fe->taps_st) {
        u8 taps[16];
        const int r = rsx_fp_texture_taps(b, n, taps);
        FP1_CMP(fe->taps_st == (r ? 1 : 2) && !memcmp(taps, fe->taps, 16), "taps");
    }
#undef FP1_CMP
    s_fp1.checked++;
    if (wn && s_fp1.bad++ < 16)
        fprintf(stderr, "[fp-1pass] MISMATCH %lld frame=%u: program %u:0x%X, %u bytes (%s):%s%c", s_fp1.bad, g_ld_frames,
                f->loc, f->off, n, hit ? "analyses kept" : "analysed", what, 10);
    return !wn;
}

static inline int ld_fp1_mode(void)
{
    const int m = g_ld_fp1;
    return __builtin_expect(m < 0, 0) ? ld_fpath_first(&g_ld_fp1, "LD_FP_1PASS") : m;
}

/* After ld_fp_memo_find missed: the memo entry for the program at (loc, off), taken in one pass, complete (its
 * constants and analyses stored), the pipeline key's hash and gamma part if the table has them. NULL: the old path. */
static ld_fp_memo_t* ld_fp1_take(u32 loc, u32 off)
{
    const int mode = ld_fp1_mode();
    if (!mode) return NULL;
    extern volatile int g_gw_on;
    if (s_wf_fpsk < 0) { const char* e = getenv("WF_FPSK"); s_wf_fpsk = e ? (*e == '1') : 1; }   /* as ld_fps_fill */
    if (!s_wf_fpsk || !g_gw_on || !ld_dopt(DOPT_FPM) || !ld_pso_memo_enabled()) { s_fp1.no_gate++; return NULL; }
    const u8* const p = guest_ptr(loc, off, 0x10000u);
    if (!p) { s_fp1.no_map++; return NULL; }
    static __attribute__((aligned(64))) u8 img[0x10000];
    ld_fp_memo_t* const e = ld_fp_memo_slot(loc, off);
    e->size = 0; e->complete = 0; e->fps_key = 0; e->fe = NULL; e->gen++;   /* nobody's copy from here on */
    ld_fp1_scan_t s;
    int r;
    for (u32 max = e->cap > 4096u ? e->cap & ~31u : 4096u;; max *= 2u) {   /* longer than the room: once more, whole */
        if (max > 0x10000u) max = 0x10000u;
        if (!ld_fp1_room(e, max)) { s_fp1.no_mem++; return NULL; }
        r = ld_fp1_scan(p, max, e->bytes, img, e->constants, &s);
        if (r != FP1_SHORT || max == 0x10000u) break;
    }
    if (r != FP1_OK) {
        if (r == FP1_SHORT) s_fp1.no_end++; else if (r == FP1_ODD) s_fp1.odd++; else s_fp1.no_room++;
        return NULL;
    }
    e->loc = loc; e->off = off; e->size = s.size;
    e->n_constants = s.n; e->nonfinite = s.nonfinite;
    e->sh_valid = 0; e->gm_valid = 0; e->taps_st = 0;
    e->fps_key = s.key | 1u;   /* never 0 */
    s_fp1.scanned++; s_fp1.bytes += s.size;
    s_fps_n.look++;
    ld_fps_t* fe = ld_fps_find(e->fps_key, s.size, e->bytes, img);
    const int hit = fe != NULL;
    if (hit) {
        ld_fps_copy(e, fe);
        s_fps_n.hit++; s_fp1.kept++;
    } else {
        e->units = rsx_fp_texture_units(e->bytes, s.size);
        e->uses_wpos = rsx_fp_uses_wpos(e->bytes, s.size);
        e->exp_units = rsx_fp_texture_exp_units(e->bytes, s.size);
        e->alias = rsx_fp_alias_hazards(e->bytes, s.size);
        fe = ld_fps_put(e);
        if (fe) { memcpy(fe->bytes, img, s.size); fe->img = 1; }
        s_fp1.analysed++;
    }
    e->fe = fe; e->fe_gen = fe ? fe->gen : 0;
    e->complete = 1;
    if (__builtin_expect(mode == 2, 0) || (hit && ld_dopt_verify_every() && s_fps_n.hit % ld_dopt_verify_every() == 0)) {
        s_fps_n.verified += mode != 2;
        if (!ld_fp1_check(e, hit)) {
            s_fps_n.bad += mode != 2;
            if (fe) { fe->valid = 0; fe->gen++; }
            e->size = 0; e->complete = 0; e->fe = NULL;
            return NULL;
        }
    }
    g_ld_fpm_take++;
    return e;
}

/* get_pso_full has its entry (f; NULL: none yet, the old path takes one): what to read the program from. */
static const u8* ld_fp1_used(ld_fp_memo_t* f, const u8* fp_uc)
{
    s_fp1_cur = ld_fp1_mode() ? f : NULL;
    return s_fp1_cur ? s_fp1_cur->bytes : fp_uc;   /* the entry's copy: ld_fp_memo_find just found them equal */
}
/* The entry the get_pso_full that just returned worked with, if it is (still) the one of the program at (loc, off). */
static ld_fp_memo_t* ld_fp1_last(u32 loc, u32 off)
{
    ld_fp_memo_t* const f = s_fp1_cur;
    if (!f || !ld_fp1_mode() || !f->size || !f->complete || f->loc != loc || f->off != off || f != ld_fp_memo_slot(loc, off))
        return NULL;
    s_fp1.record++;
    return f;
}
/* rsx_fp_texture_taps of the program get_pso_full works with, kept with its other analyses. */
static int ld_fp1_taps(const u8* fp_uc, u32 fp_size, u8 taps[16])
{
    ld_fp_memo_t* const f = s_fp1_cur;
    if (!f || !ld_fp1_mode() || fp_uc != f->bytes || fp_size != f->size) return rsx_fp_texture_taps(fp_uc, fp_size, taps);
    if (!f->taps_st) {
        ld_fps_t* const fe = ld_fps_entry(f);
        if (fe && fe->taps_st) { f->taps_st = fe->taps_st; memcpy(f->taps, fe->taps, 16); s_fp1.taps_kept++; }
        else {
            f->taps_st = rsx_fp_texture_taps(fp_uc, fp_size, f->taps) ? 1 : 2;   /* 2: it packs or unpacks (the 0) */
            if (fe) { fe->taps_st = f->taps_st; memcpy(fe->taps, f->taps, 16); }
        }
    } else s_fp1.taps_kept++;
    memcpy(taps, f->taps, 16);
    return f->taps_st == 1;
}

/* At a present: the lines of LD_FP_1PASS and LD_FPS_2WAY, when 5 s have passed (now: GetTickCount64). */
static void ld_fp1_present(unsigned long long now)
{
    static unsigned long long t5;
    static long long l_bad, l_mem, l_tbad;
    static int st1, st2 = -1;
    if (st2 < 0) { st1 = ld_fpath_stats("LD_FP_1PASS_STATS"); st2 = ld_fpath_stats("LD_FPS_2WAY_STATS"); t5 = now; }
    if (now - t5 < 5000ull) return;
    t5 = now;
    if (st1 || g_ld_fp1 == 2 || s_fp1.bad != l_bad || s_fp1.no_mem != l_mem)
        fprintf(stderr, "[fp-1pass] per 5s: mode %d, programs read %lld (%lld bytes each), analyses kept %lld, made %lld; records "
                        "without a comparison %lld, fetch counts kept %lld; the old way: switches %lld, not mapped %lld, no end "
                        "%lld, constants %lld, branch with a constant %lld, no memory %lld (total); buffers grown %lld, table "
                        "entries turned %lld; check total %lld, mismatches %lld%c",
                g_ld_fp1, s_fp1.scanned, s_fp1.scanned ? s_fp1.bytes / s_fp1.scanned : 0, s_fp1.kept, s_fp1.analysed,
                s_fp1.record, s_fp1.taps_kept, s_fp1.no_gate, s_fp1.no_map, s_fp1.no_end, s_fp1.no_room, s_fp1.odd,
                s_fp1.no_mem, s_fp1.grown, s_fp1.imaged, s_fp1.checked, s_fp1.bad, 10);
    l_bad = s_fp1.bad; l_mem = s_fp1.no_mem;
    s_fp1.scanned = s_fp1.bytes = s_fp1.kept = s_fp1.analysed = s_fp1.record = s_fp1.taps_kept = 0;
    s_fp1.no_gate = s_fp1.no_map = s_fp1.no_end = s_fp1.no_room = s_fp1.odd = s_fp1.grown = s_fp1.imaged = 0;
    if (st2 || g_ld_fps_2way == 2 || s_fpw.bad != l_tbad)
        fprintf(stderr, "[fps-2way] per 5s: mode %d, looked up %lld, found %lld (second place %lld); stored %lld: over another "
                        "program %lld, into a free place %lld, over itself %lld; one place a program would have missed %lld; "
                        "check total %lld, mismatches %lld%c",
                g_ld_fps_2way, s_fpw.look, s_fpw.hit, s_fpw.hit1, s_fpw.put_other + s_fpw.put_free + s_fpw.put_same,
                s_fpw.put_other, s_fpw.put_free, s_fpw.put_same, s_fpw.sim_miss, s_fpw.checked, s_fpw.bad, 10);
    l_tbad = s_fpw.bad;
    s_fpw.look = s_fpw.hit = s_fpw.hit1 = s_fpw.put_other = s_fpw.put_free = s_fpw.put_same = s_fpw.sim_miss = 0;
}
#endif /* RSX_LD_FP1PASS_H */
