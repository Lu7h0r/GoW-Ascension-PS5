/* rsx_ld_psocount.h -- LD_PSO_COUNT: a counter only, nothing is kept or reused. Include once, from rsx_live_draw.c,
 * after ld_psc_put.
 *
 * DRAWOPT_PSO's memo (ld_psc_find) is emptied whenever a register outside its short list changes; about 330 draws a
 * frame of God of War: Ascension then run get_pso_full, most of them for a pipeline that was chosen many times
 * before. A table keyed by the VALUES of everything get_pso_full reads would answer those -- if they do come back:
 * building that key is estimated at 0.3 us, so it pays at a hit rate near 90 % and not at 50 %. This counts what such a
 * table (1,024 pairs) would have answered. For every get_pso_full it hashes the inputs, looks the hash up, and
 * compares the pipeline key found with the one just made: "another pipeline" must stay 0, or an input is missing here.
 * "The same pipeline as before" is the most any key could reach.
 * Inputs: the transform program (hash, start, length, its texture units), the fragment program's instructions (its
 * entry in DRAWOPT_FPM's table and that entry's generation; without one the draw is counted apart), SHADER_CONTROL,
 * SHADER_WINDOW if the program reads WPOS, SHADER_PACKER, the surface format, the render state without the alpha
 * reference, LD_RES_SCALE, LD_FX_BOX, the constant mode, the vertex layout, the vertex textures, five words of every
 * enabled texture unit (its size too when it is texel-addressed, size and border when it is a depth format), and
 * LD_PSO_SAME's hand-checked ones: depth snapshots, depth bounds, the surface probe, and LD_FULLRES_FX's units.
 *   LD_PSO_COUNT=1    count, a line every 5 s (default off)
 *   g_ld_pso_count    the lab's live switch (0, 1) */
#ifndef RSX_LD_PSOCOUNT_H
#define RSX_LD_PSOCOUNT_H

volatile int g_ld_pso_count = -1;   /* -1: LD_PSO_COUNT not read yet */
static __attribute__((used, aligned(64))) struct {
    long long full, seen, fresh, no_entry, no_record, no_pso, other, same_pso, replaced;
    long long words, pad[6];
} s_pcn;
#define LD_PCN_SETS 1024u
static struct { u64 in, key; } s_pcn_t[LD_PCN_SETS][2];
static u8 s_pcn_next[LD_PCN_SETS];
static u64 s_pcn_key[LD_PCN_SETS][2];   /* the pipeline keys alone: the most any key of the inputs could reach */
static u8 s_pcn_knext[LD_PCN_SETS];

static __declspec(noinline) void ld_pso_count_note(const rsx_vertex_layout_plan* ml, int packed, ID3D12PipelineState* pso)
{
    s_pcn.full++;
    if (!pso) { s_pcn.no_pso++; return; }
    if (!s_pso_same.valid || s_pso_same.pso != pso) { s_pcn.no_record++; return; }   /* (ld_pso_same_take's record) */
    const u64 pk = g_ld_current_pso.key;
    {   /* the same pipeline as one of the last ones? */
        const u32 set = (u32)(pk ^ pk >> 32) & (LD_PCN_SETS - 1u);
        u64* const p = s_pcn_key[set];
        if (p[0] == pk || p[1] == pk) { s_pcn.same_pso++; s_pcn_knext[set] = p[0] == pk; }
        else { p[s_pcn_knext[set]] = pk; s_pcn_knext[set] ^= 1u; }
    }
    const ld_fps_t* const fe = ld_fps_entry(s_pso_same.fpm);
    if (!fe || !ld_fp_constants_buffered()) { s_pcn.no_entry++; return; }   /* (literal constants are part of the key) */
    u32 w[256]; u32 n = 0;   /* 29, up to 4 for each of 16 units (LD_FULLRES_FX) and 8 for each of 16 units: 221 */
#define PCN(v) (w[n++] = (u32)(v))
#define PCN64(v) do { const u64 v_ = (u64)(v); PCN(v_); PCN(v_ >> 32); } while (0)
    PCN64(g_ld_current_pso.vp_hash); PCN(g_ld_current_pso.vp_start); PCN(g_ld_current_pso.vp_instrs);
    PCN(g_ld_current_pso.txl_mask); PCN(g_ld_current_pso.vtex_mask);
    PCN(fe - s_fps); PCN(fe->gen);
    PCN(rsx_dsp_reg(&g.rsx, 0x1D60u));
    PCN(fe->uses_wpos ? rsx_dsp_reg(&g.rsx, 0x1D88u) & 0xFFFFFu : 0u);
    PCN(rsx_dsp_reg(&g.rsx, 0x1FECu)); PCN(rsx_dsp_reg(&g.rsx, 0x0208u) & 0x1Fu);
    PCN(g_ld_rs); PCN(ld_fx_box_on()); PCN(s_pso_same.cmode); PCN(s_pso_same.dbounds);
    PCN(ml != NULL); PCN(packed); PCN(ml ? ml->mask : 0u); PCN(ml ? ml->stride : 0u); PCN64(s_pso_same.raw_sig);
    PCN(s_pso_same.surf_probe); PCN(s_pso_same.depth_units); PCN64(s_pso_same.zsig);
    render_state_t rs;
    decode_render_state(&rs);
    PCN64(ld_hash_structural_render_state(&rs, 1469598103934665603ull));
    PCN(g_ld_cur_fx_units);
    for (u32 u = 0; g_ld_cur_fx_units >> u; u++)
        if ((g_ld_cur_fx_units >> u) & 1u)
            for (u32 k = 0; k < sizeof g_ld_cur_fx_ds[0] / sizeof g_ld_cur_fx_ds[0][0]; k++) {
                u32 b; memcpy(&b, &g_ld_cur_fx_ds[u][k], 4); PCN(b);
            }
    for (u32 u = 0; u < 16u; u++) {
        const u32 base = 0x1A00u + u * 0x20u;
        if (!(rsx_dsp_reg(&g.rsx, base + 0x0Cu) >> 31)) continue;
        const u32 f = rsx_dsp_reg(&g.rsx, base + 0x04u), bf = (f >> 8) & 0x9Fu;
        PCN(u); PCN(f); PCN(rsx_dsp_reg(&g.rsx, base + 0x08u)); PCN(rsx_dsp_reg(&g.rsx, base + 0x0Cu));
        PCN(rsx_dsp_reg(&g.rsx, base + 0x10u)); PCN(rsx_dsp_reg(&g.rsx, base + 0x14u));
        const int depth = bf >= 0x90u && bf <= 0x93u;
        if (depth || (f >> 8 & 0x40u)) PCN(rsx_dsp_reg(&g.rsx, base + 0x18u));
        if (depth) PCN(rsx_dsp_reg(&g.rsx, base + 0x1Cu));
    }
#undef PCN64
#undef PCN
    s_pcn.words += n;
    const u64 in = fnv1a(w, n * 4u, 1469598103934665603ull) | 1ull;
    const u32 set = (u32)(in >> 1 ^ in >> 33) & (LD_PCN_SETS - 1u);
    for (u32 k = 0; k < 2u; k++) {
        if (s_pcn_t[set][k].in != in) continue;
        s_pcn.seen++;
        if (s_pcn_t[set][k].key != pk && s_pcn.other++ < 16)
            fprintf(stderr, "[pso-count] the same inputs, another pipeline %lld frame=%u: %016llX, was %016llX%c", s_pcn.other,
                    g_ld_frames, (unsigned long long)pk, (unsigned long long)s_pcn_t[set][k].key, 10);
        s_pcn_t[set][k].key = pk;
        s_pcn_next[set] = (u8)(k ^ 1u);
        return;
    }
    s_pcn.fresh++;
    const u32 at = s_pcn_next[set];
    s_pcn.replaced += s_pcn_t[set][at].in != 0;
    s_pcn_t[set][at].in = in; s_pcn_t[set][at].key = pk;
    s_pcn_next[set] = (u8)(at ^ 1u);
}
/* After a get_pso_full and its ld_pso_same_take. */
static inline void ld_pso_count(const rsx_vertex_layout_plan* ml, int packed, ID3D12PipelineState* pso)
{
    if (__builtin_expect(g_ld_pso_count == 0, 1)) return;
    if (g_ld_pso_count < 0) { const char* e = getenv("LD_PSO_COUNT"); g_ld_pso_count = e && e[0] == '1'; }
    if (g_ld_pso_count) ld_pso_count_note(ml, packed, pso);
}
/* At a present: the line, when 5 s have passed (now: GetTickCount64). */
static void ld_pso_count_present(unsigned long long now)
{
    static unsigned long long t5;
    if (!t5) t5 = now;
    if (now - t5 < 5000ull) return;
    t5 = now;
    if (g_ld_pso_count <= 0 || !s_pcn.full) return;
    const long long asked = s_pcn.seen + s_pcn.fresh;
    fprintf(stderr, "[pso-count] per 5s: get_pso_full %lld: a table by the inputs would have answered %lld of %lld (%.1f %%), new "
                    "%lld (%lld over another); the same pipeline as before %lld (%.1f %%); no instruction entry %lld, no record "
                    "%lld, no pipeline %lld; the same inputs with another pipeline %lld (total); key %lld words%c",
            s_pcn.full, s_pcn.seen, asked, asked ? 100.0 * (double)s_pcn.seen / (double)asked : 0.0, s_pcn.fresh, s_pcn.replaced,
            s_pcn.same_pso, 100.0 * (double)s_pcn.same_pso / (double)s_pcn.full, s_pcn.no_entry, s_pcn.no_record, s_pcn.no_pso,
            s_pcn.other, asked ? s_pcn.words / asked : 0, 10);
    s_pcn.full = s_pcn.seen = s_pcn.fresh = s_pcn.no_entry = s_pcn.no_record = s_pcn.no_pso = s_pcn.same_pso = 0;
    s_pcn.replaced = s_pcn.words = 0;
}
#endif /* RSX_LD_PSOCOUNT_H */
