/* rsx_ld_fps2way.h -- LD_FPS_2WAY: where DRAWOPT_FPM's table keeps a program's analyses. Include once, from
 * rsx_live_draw.c, right after the table (s_fps); ld_fps_entry, ld_fps_fill and ld_fps_put all ask here.
 *
 * The place was key & 2047, but the key's bit 0 is always set (0 means "no key"), so only the odd half of the table
 * could be used: 1,024 places for one program each, and two programs of a scene with the same place analysed each
 * other away at every draw (rsx_fp_alias_hazards and the rest: 5-6 us on the PC for 2,000 bytes). With LD_FPS_2WAY
 * (default on; =0: as before) the same 2,048 entries are 1,024 pairs: a program may sit in either place of its pair,
 * and a new one takes the place of the one not used for longer. The odd place of a pair is the old place, so a flip
 * of the switch finds what is there. Which entry answers is still decided by the instructions, compared byte for
 * byte; an entry that takes another program moves its generation (ld_fps_put), as before.
 *   LD_FPS_2WAY=2         the analyses of every entry found are made again and compared, and the old table is played
 *                         along (what it would have missed); a line every 5 s (ld_fp1_present)
 *   LD_FPS_2WAY_STATS=1   the line in mode 1 too
 *   g_ld_fps_2way         the lab's live switch (0, 1, 2) */
#ifndef RSX_LD_FPS2WAY_H
#define RSX_LD_FPS2WAY_H

volatile int g_ld_fps_2way = -1;   /* -1: LD_FPS_2WAY not read yet */
volatile int g_ld_fp1 = -1;        /* -1: LD_FP_1PASS (rsx_ld_fp1pass.h) not read yet */
static __attribute__((used, aligned(64))) struct {   /* the drawing thread's own */
    long long look, hit, hit1;                 /* asked, found, found in the pair's second place to be looked at */
    long long put_other, put_free, put_same;   /* stored over another program, in a free place, over the same key */
    long long sim_miss, checked, bad;
    long long pad[7];
} s_fpw;
#define LD_FPS_SETS (LD_FPS_N / 2u)
static u8 s_fps_next[LD_FPS_SETS];   /* the place of the pair the next new program takes */

static inline int ld_fps_2way_mode(void)
{
    const int m = g_ld_fps_2way;
    return __builtin_expect(m < 0, 0) ? ld_fpath_first(&g_ld_fps_2way, "LD_FPS_2WAY") : m;
}
/* LD_FP_1PASS: two programs of `size` bytes with their constant slots zeroed: all the same? (The first slot is an
 * instruction in both, and an instruction says whether a constant follows it: equal bytes, equal walks.) */
static inline int ld_fps_same_image(const u8* a, const u8* b, u32 size)
{
    u32 i = 0;
    for (; i + 64u <= size; i += 64u) {
        const __m128i x = _mm_xor_si128(_mm_loadu_si128((const __m128i*)(a + i)), _mm_loadu_si128((const __m128i*)(b + i)));
        const __m128i y = _mm_xor_si128(_mm_loadu_si128((const __m128i*)(a + i + 16)), _mm_loadu_si128((const __m128i*)(b + i + 16)));
        const __m128i z = _mm_xor_si128(_mm_loadu_si128((const __m128i*)(a + i + 32)), _mm_loadu_si128((const __m128i*)(b + i + 32)));
        const __m128i w = _mm_xor_si128(_mm_loadu_si128((const __m128i*)(a + i + 48)), _mm_loadu_si128((const __m128i*)(b + i + 48)));
        const __m128i d = _mm_or_si128(_mm_or_si128(x, y), _mm_or_si128(z, w));
        if (_mm_movemask_epi8(_mm_cmpeq_epi8(d, _mm_setzero_si128())) != 0xFFFF) return 0;
    }
    for (; i < size; i += 16u)
        if (_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_loadu_si128((const __m128i*)(a + i)),
                                             _mm_loadu_si128((const __m128i*)(b + i)))) != 0xFFFF) return 0;
    return 1;
}
/* e holds the program of key k: size bytes at `bytes`, image `img` (LD_FP_1PASS; NULL: the old path has none). */
static int ld_fps_is(ld_fps_t* e, u64 k, u32 size, const u8* bytes, const u8* img)
{
    if (!e->valid || e->key != k || e->size != size) return 0;
    if (img && e->img) return ld_fps_same_image(img, e->bytes, size);
    if (!rsx_fp_same_instructions(bytes, e->bytes, size)) return 0;
    if (img) { memcpy(e->bytes, img, size); e->img = 1; }   /* stored by the old path: the same instructions, as an image */
    return 1;
}
static __declspec(noinline) void ld_fps_2way_check(const ld_fps_t* e, u64 k, u32 size, const u8* bytes)
{
    static u64 one[LD_FPS_N];   /* the old table, keys only */
    if (one[k & (LD_FPS_N - 1u)] != k) { s_fpw.sim_miss++; one[k & (LD_FPS_N - 1u)] = k; }
    if (!e) return;
    const int bad = rsx_fp_texture_units(bytes, size) != e->units || rsx_fp_uses_wpos(bytes, size) != e->uses_wpos ||
                    rsx_fp_texture_exp_units(bytes, size) != e->exp_units || rsx_fp_alias_hazards(bytes, size) != e->alias ||
                    (e->sh_valid && rsx_fp_structural_hash(bytes, size, e->sh_seed) != e->sh_hash) ||
                    (e->gm_valid && rsx_fp_texture_gamma_units(bytes, size, e->gm_masks) != e->gm_units) ||
                    !rsx_fp_same_instructions(bytes, e->bytes, size);
    s_fpw.checked++;
    if (bad && s_fpw.bad++ < 16)
        fprintf(stderr, "[fps-2way] MISMATCH %lld frame=%u: a kept analysis of a program of %u bytes differs%c", s_fpw.bad,
                g_ld_frames, size, 10);
}
/* The entry with these instructions, or NULL. */
static ld_fps_t* ld_fps_find(u64 k, u32 size, const u8* bytes, const u8* img)
{
    const int mode = ld_fps_2way_mode();
    s_fpw.look++;
    if (!mode) {
        ld_fps_t* const e = &s_fps[k & (LD_FPS_N - 1u)];
        const int is = ld_fps_is(e, k, size, bytes, img);
        s_fpw.hit += is;
        return is ? e : NULL;
    }
    const u32 set = (u32)(k >> 1) & (LD_FPS_SETS - 1u);
    ld_fps_t* const pair = &s_fps[set * 2u];
    ld_fps_t* e = NULL;
    const u32 first = (u32)s_fps_next[set] ^ 1u;   /* the one used last */
    if (ld_fps_is(&pair[first], k, size, bytes, img)) e = &pair[first];
    else if (ld_fps_is(&pair[first ^ 1u], k, size, bytes, img)) {
        e = &pair[first ^ 1u];
        s_fps_next[set] = (u8)first;
        s_fpw.hit1++;
    }
    s_fpw.hit += e != NULL;
    if (__builtin_expect(mode == 2, 0)) ld_fps_2way_check(e, k, size, bytes);
    return e;
}
/* The entry a program with key k is to be stored in (whatever it holds is replaced). */
static ld_fps_t* ld_fps_place(u64 k)
{
    ld_fps_t* e;
    if (!ld_fps_2way_mode()) e = &s_fps[k & (LD_FPS_N - 1u)];
    else {
        const u32 set = (u32)(k >> 1) & (LD_FPS_SETS - 1u);
        ld_fps_t* const pair = &s_fps[set * 2u];
        const u32 w = pair[0].valid && pair[0].key == k ? 0u : pair[1].valid && pair[1].key == k ? 1u :
                      !pair[0].valid ? 0u : !pair[1].valid ? 1u : s_fps_next[set];
        s_fps_next[set] = (u8)(w ^ 1u);
        e = &pair[w];
    }
    if (!e->valid) s_fpw.put_free++;
    else if (e->key == k) s_fpw.put_same++;
    else s_fpw.put_other++;
    return e;
}
#endif /* RSX_LD_FPS2WAY_H */
