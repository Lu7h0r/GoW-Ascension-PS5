/* The conversion of a draw's vertices once it is known what the GPU needs of them (v00.99), and the second half of
 * rsx_vtx_run.h. Included once into rsx_live_draw.c, after rsx_edge_light.h.
 *
 * GOWA_EDGE_GPU_SKIP (default on). A draw that EDGE's lighting pass takes (rsx_edge_light.h; ~530 a frame of ~2,425) reads
 * its vertices from the pass's lit buffer. The pass copies every slot of the converted vertices there and then writes ids
 * 27-30 (slots a7 a8 a14 a15) over the copy, and a4 a5 too for a record with EG_FLAG_NT: all three shaders, every vertex of
 * every segment. Of those it reads only a7 (the binormal or the tangent) and a4 (the normal). So the walker's conversion of
 * a8, a14, a15 -- and of a5 under EG_FLAG_NT -- is read by nobody, and is left out: those slots of the vertex ring keep
 * whatever the staging copy held.
 * Whether the pass takes a draw is ld_eg_note_draw's answer, which needs the draw's place in the ring and so comes after the
 * test for room in the rings. The conversion of a draw that may be taken (positions F32x3 at EDGE's stride of 54, one of the
 * four slots in the layout) therefore waits for it: ld_vl_defer at the fetch, ld_vl_upload right after ld_eg_note_draw.
 *   taken: converted without those slots;
 *   not taken, for whatever reason (lit by the SPU, no input, no room, a refused record, no pipeline): all of it;
 *   the rings are full: all of it before that flush, as the fetch would have (ld_vl_stage);
 *   taken, but bound from the vertex ring after all (ld_eg_vb says so after a flush in the middle of the draw that began
 *   a new ring epoch): all of it into the ring before the draw is recorded, so it is the draw it was before (ld_vl_vb).
 * Only a draw whose conversion cannot fail waits (W_VDIRECT's rule: every array it reads mapped in one piece), and none while
 * a diagnostic reads the staging copy. The guest's bytes are read during the same draw as before, so before any label,
 * semaphore or report behind it.
 * =0: converted at the fetch, as before. =2: also converted whole the old way and the slots that were not left out compared
 * (a difference is counted, printed, and the old bytes used), and the slots left out are filled with a NaN pattern
 * (0xFFC0DEAD): a slot the pass did not write after all is then plain to see in the picture instead of nearly right.
 * [vtx-skip] every 5 s with =2, with GOWA_EDGE_GPU_SKIP_STATS=1, or when something is wrong (a difference; a draw bound from
 * the ring after its slots were left out; segments the pass lost). The lab may change g_ld_eg_skip at any time: it is read
 * once a draw, at the fetch. */
volatile int g_ld_eg_skip = -1;   /* -1 not read yet, 0 off, 1 on, 2 on and compared */
/* LD_VTX_POS (v01.05; default on; the lab's "sw vpos <n>"). The depth passes (the shadow maps and the picture's own depth
 * first; more than half of a heavy scene's draws) read positions only: three floats a vertex, one run. They were converted
 * into the staging copy and copied from there into the vertex ring. Now such a draw waits, as above, until its place in the
 * ring is known and is converted right into it, with streaming stores of whole lines (rsx_vertex_fetch_pos_nt). (W_VDIRECT=1
 * did that with 16-byte stores of the general loop, and was no faster.)
 * =0: as before. =1: on, asking memory for the bytes 512 in front. =2: also converted the old way and compared (a difference
 * is counted, printed, and the old bytes used); from 3: the distance in 64-byte lines, to measure. [vtx-pos] every 5 s with =2 or
 * LD_VTX_POS_STATS=1, or when something differed. */
volatile int g_ld_vtx_pos = -1;
static struct { int on; long long draws, verts, plain, n, bad; } s_vp;
static struct __attribute__((aligned(64))) {
    int defer;                    /* this draw's vertices are not converted yet */
    int chk;                      /* ...and will be compared (=2) */
    u32 skipped;                  /* slots of this draw left out of the ring (a bit a slot) */
    u32 bytes;                    /* its bytes in the ring */
    long long waited, taken, nt, verts, left;   /* draws that waited; of them taken, with EG_FLAG_NT; vertices taken; slots x vertices left out */
    long long nt_run;             /* vertices of the draws with EG_FLAG_NT that are one run (LD_VTX_RUN): what raw records would save on */
    /* the second line: the cases that convert everything, and the checks */
    long long whole, flush, late;               /* not taken by the pass; before a ring flush; at the bind */
    long long no_diag, no_plan, no_slot;        /* did not wait: a diagnostic; an array without one mapping; nothing to leave out */
} s_vl __attribute__((used));     /* (the walker's own cache lines) */
static struct {
    u8* buf; u64 cap;
    long long vl_n, vl_bad, vr_n, vr_bad, vr_plan;
} s_vlc;                          /* the comparisons (=2 only) */

static void gg2_vcopy(void* dst, const void* src, size_t n);   /* (below: the ring copy of any other draw) */

/* ---- the comparisons ---- */
static int ld_vlc_room(u64 bytes)
{
    if (bytes <= s_vlc.cap) return 1;
    u8* b = (u8*)realloc(s_vlc.buf, (size_t)(bytes + (bytes >> 1)));
    if (!b) return 0;
    s_vlc.buf = b; s_vlc.cap = bytes + (bytes >> 1);
    return 1;
}
/* The draw's vertices the old way (the list, every slot) against dc.compact_verts, but for the slots of `skip`, and its
 * result (0: ATTR0 could not be read, the draw is dropped) against `res`. Where they differ the old bytes and the old
 * result stay: returns the result to go on with. */
static __attribute__((noinline, cold)) int ld_vlc_compare(u32 skip, int res, const char* what, long long* n_chk, long long* n_bad)
{
    const u32 n = dc.n_refs, stride = dc.fetch_plan.layout.stride, slots = dc.fetch_plan.layout.count;
    const u64 bytes = (u64)n * stride;
    if (!n || !stride || !ld_vlc_room(bytes)) return res;
    if (s_vr.on) rsx_vertex_fill_run_refs(dc.refs, s_vr.v0, s_vr.base, n);
    const u32 keep = dc.fetch_plan.skip;
    dc.fetch_plan.skip = 0;
    const int ok = rsx_vertex_fetch_many(&dc.fetch_plan, dc.refs, n, s_vlc.buf);
    dc.fetch_plan.skip = keep;
    (*n_chk)++;
    u32 bad = 0, bv = 0, bs = 0;
    for (u32 v = 0; v < n && ok && res; v++)
        for (u32 s = 0; s < slots; s++)
            if (!((skip >> s) & 1u) && memcmp(dc.compact_verts + (size_t)v * stride + s * 16u, s_vlc.buf + (size_t)v * stride + s * 16u, 16)) {
                if (!bad++) { bv = v; bs = s; }
            }
    if (!ok == !res && !bad) return res;
    if (++*n_bad <= 12) {
        const u32* a = (const u32*)(dc.compact_verts + (size_t)bv * stride + bs * 16u);
        const u32* b = (const u32*)(s_vlc.buf + (size_t)bv * stride + bs * 16u);
        fprintf(stderr, "[%s] MISMATCH %lld frame %u: %u slot values of %u vertices x %u slots (left out: 0x%X; read: %d, the old way %d); first vertex %u "
                        "a%u %08X %08X %08X %08X, old %08X %08X %08X %08X%c", what, *n_bad, g_ld_frames, bad, n, slots, skip,
                res, ok, bv, dc.fetch_plan.layout.attrs[bs], a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3], 10);
    }
    if (ok) memcpy(dc.compact_verts, s_vlc.buf, (size_t)bytes);
    return ok;
}

/* ---- LD_VTX_RUN ---- */
/* What cannot change once the renderer runs: a CPU with the fast loops, and nothing on that reads dc.refs elsewhere. */
static __attribute__((noinline, cold)) void ld_vrun_setup(void)
{
    const char* e = getenv("LD_VTX_RUN");
    if (g_ld_vtx_run < 0) g_ld_vtx_run = !e || !*e ? 1 : *e == '0' ? 0 : *e == '2' ? 2 : 1;
    if (!s_wk_init) wk_setup();
    e = getenv("LD_VTX_BATCH");
    const char* why = !rsx_vertex_run_ok() ? "no AVX2 and FMA, or LD_VTX_FAST / LD_VTX_SIMD is off" : (e && *e == '0') ? "LD_VTX_BATCH=0" :
                      s_wk_diag ? "a diagnostic that reads the draw's references" : s_wk_vdirect ? "W_VDIRECT" :
                      ld_vtx_raw_enabled() ? "LD_VTX_RAW" : ld_vx_enabled() ? "LD_VTX_ASYNC" : NULL;
    s_vr.gate = why ? -1 : 1;
    if (why && g_ld_vtx_run > 0) fprintf(stderr, "[vtx-run] LD_VTX_RUN off: %s%c", why, 10);
}
/* Before a draw's index pass. (A layout with no slots goes one reference at a time: it keeps the list.) */
static inline void ld_vrun_begin(int packed_payload)
{
    s_vr.on = 0;
    if (__builtin_expect(!s_vr.gate, 0)) ld_vrun_setup();
    const int m = g_ld_vtx_run;
    s_vr.chk = m == 2;
    s_vr.want = m > 0 && s_vr.gate > 0 && packed_payload && s_gp_mode <= 0 && !s_gg_ceil;
}
static __attribute__((noinline, cold)) void ld_vrun_check_plan(void)
{
    static rsx_vertex_fetch_plan p;
    rsx_vertex_fill_run_refs(dc.refs, s_vr.v0, s_vr.base, dc.n_refs);
    p = dc.fetch_plan;
    rsx_vertex_fetch_plan_prepare(&p, dc.refs, dc.n_refs);
    if (!memcmp(&p, &dc.fetch_plan, sizeof p)) return;
    if (++s_vlc.vr_plan <= 12)
        fprintf(stderr, "[vtx-run] PLAN MISMATCH %lld frame %u: %u vertices from %u, base %u%c", s_vlc.vr_plan, g_ld_frames, dc.n_refs,
                s_vr.v0, s_vr.base, 10);
    dc.fetch_plan = p;
}
/* rsx_vertex_fetch_plan_prepare for the draw's references. */
static inline void ld_vrun_prepare(void)
{
    if (!s_vr.on) { rsx_vertex_fetch_plan_prepare(&dc.fetch_plan, dc.refs, dc.n_refs); return; }
    rsx_vertex_fetch_plan_prepare_run(&dc.fetch_plan, s_vr.v0, s_vr.base, dc.n_refs);
    if (__builtin_expect(s_vr.chk, 0)) ld_vrun_check_plan();
}
/* The draw's vertices into the staging copy (but for the slots of dc.fetch_plan.skip). 0: ATTR0 could not be read. */
static int ld_vtx_convert(void)
{
    if (!s_vr.on) return gg2_vfetch(&dc.fetch_plan, dc.refs, dc.n_refs, dc.compact_verts);
    const unsigned long long t0 = s_gg_prof ? __rdtsc() : 0;
    int r = rsx_vertex_fetch_run(&dc.fetch_plan, s_vr.v0, s_vr.base, dc.n_refs, dc.compact_verts);
    if (__builtin_expect(r < 0, 0)) {   /* (the test switches of rsx_vertex_compact.c changed since the draw's plan) */
        rsx_vertex_fill_run_refs(dc.refs, s_vr.v0, s_vr.base, dc.n_refs);
        s_vr.on = 0; s_vr.lists++;
        r = rsx_vertex_fetch_many(&dc.fetch_plan, dc.refs, dc.n_refs, dc.compact_verts);
    }
    if (s_gg_prof) s_gp_cur[s_gg_infetch ? GP_VCF : GP_VCU] += __rdtsc() - t0;
    if (__builtin_expect(s_vr.chk && s_vr.on, 0)) r = ld_vlc_compare(dc.fetch_plan.skip, r, "vtx-run", &s_vlc.vr_n, &s_vlc.vr_bad);
    return r;
}

/* ---- GOWA_EDGE_GPU_SKIP ---- */
#define LD_VL_SLOTS ((1u << 5) | (1u << 8) | (1u << 14) | (1u << 15))
#define LD_VL_POISON 0xFFC0DEADu
/* LD_VTX_HELP: any other draw whose conversion cannot fail waits too, for the helper (LD_VTX_LIST: also one with a list). */
static __attribute__((noinline)) int ld_vh_defer(const rsx_vertex_layout_plan* L)
{
    if (!L->stride || L->stride > 256u || !ld_vh_on() || (!s_vr.on && !ld_vh_list_ok())) return 0;
    const rsx_vertex_fetch_plan* fp = &dc.fetch_plan;
    if (!s_wk_init) wk_setup();
    if (s_wk_diag || dc.raw || dc.vx_pending || fp->inline_data || g_ld_edge_wait || s_gg_ceil_now || g_w2_noread_all || s_vr.chk ||
        ld_vtx_recheck_on() || ld_movie_composite_ui_enabled() || g_ld_debug_layer_enabled) return 0;
    for (u32 slot = 0; slot < L->count; slot++) {
        const u32 a = L->attrs[slot];
        const rsx_vertex_fetch_attr* f = &fp->attr[a];
        if (!f->desc.type || !f->desc.size) continue;
        if (!f->stable_base || f->desc.frequency > 1) return 0;
        if (!a && (f->desc.type < RSX_VTX_TYPE_SNORM16 || f->desc.type > RSX_VTX_TYPE_UINT8)) return 0;   /* (LD_VTX_ASYNC's rule) */
    }
    s_vl.defer = 1;
    s_vl.chk = 0;
    return 1;
}
static __attribute__((noinline)) int ld_vl_defer_ok(const rsx_vertex_layout_plan* L)
{
    if (__builtin_expect(g_ld_eg_skip < 0, 0)) {
        const char* e = getenv("GOWA_EDGE_GPU_SKIP");
        g_ld_eg_skip = !e || !*e ? 1 : *e == '0' ? 0 : *e == '2' ? 2 : 1;
    }
    const int m = g_ld_eg_skip;
    if (m <= 0 || s_eg.state <= 0) return ld_vh_defer(L);   /* (the first draw of all makes the pass, in ld_eg_note_draw) */
    const rsx_vertex_fetch_plan* fp = &dc.fetch_plan;
    if (!(L->mask & LD_VL_SLOTS)) { s_vl.no_slot++; return ld_vh_defer(L); }   /* nothing to leave out */
    if (!s_wk_init) wk_setup();
    if (s_wk_diag || dc.raw || dc.vx_pending || fp->inline_data || g_ld_edge_wait || s_gg_ceil_now || g_w2_noread_all ||
        ld_vtx_recheck_on() || ld_movie_composite_ui_enabled() || g_ld_debug_layer_enabled) { s_vl.no_diag++; return 0; }
    for (u32 slot = 0; slot < L->count; slot++) {
        const rsx_vertex_fetch_attr* f = &fp->attr[L->attrs[slot]];
        if (!f->desc.type || !f->desc.size) continue;
        if (!f->stable_base || f->desc.frequency > 1) { s_vl.no_plan++; return 0; }
    }
    s_vl.defer = 1;
    s_vl.chk = m == 2;
    s_vl.waited++;
    return 1;
}
/* At the fetch: 1 = this draw's conversion waits for ld_eg_note_draw. */
static __attribute__((noinline)) int ld_vp_defer_ok(void)
{
    if (__builtin_expect(g_ld_vtx_pos < 0, 0)) { const char* e = getenv("LD_VTX_POS"); g_ld_vtx_pos = e && *e ? atoi(e) & 0x3F : 1; }
    const rsx_vertex_fetch_plan* fp = &dc.fetch_plan;
    const rsx_vertex_fetch_attr* f = &fp->attr[fp->layout.attrs[0]];
    if (!g_ld_vtx_pos || !f->stable_base || f->desc.frequency > 1 || f->desc.type != RSX_VTX_TYPE_FLOAT || f->desc.size != 3) return 0;
    if (!s_wk_init) wk_setup();
    if (s_wk_diag || dc.raw || dc.vx_pending || fp->inline_data || g_ld_edge_wait || s_gg_ceil_now || g_w2_noread_all || s_vr.chk ||
        ld_vtx_recheck_on() || ld_movie_composite_ui_enabled() || g_ld_debug_layer_enabled) return 0;
    s_vp.on = 1;
    s_vl.defer = 1;
    s_vl.chk = 0;
    return 1;
}
static inline int ld_vl_defer(const rsx_vertex_layout_plan* L)
{
    if (L->count == 1) return s_vr.on ? L->stride == 16u && ld_vp_defer_ok() : ld_vh_defer(L);   /* LD_VTX_POS; LD_VTX_LIST */
    const rsx_dsp_vertex_attr* a0 = &dc.fetch_plan.attr[0].desc;
    if (a0->stride != 54 || a0->type != RSX_VTX_TYPE_FLOAT || a0->size != 3) return ld_vh_defer(L);   /* most draws */
    return ld_vl_defer_ok(L);
}
/* Before a draw's fetch: nothing of the last one. */
static inline void ld_vl_begin(void) { s_vl.defer = 0; s_vl.skipped = 0; s_vr.on = 0; s_vp.on = 0; }
/* The rings are recycled before this draw's upload: all of its vertices first, as the fetch would have (then the staging
 * copy is uploaded as any other draw's). */
static int ld_vl_stage(void)
{
    s_vl.defer = 0; s_vp.on = 0;
    s_vl.flush++;
    if (g_ldp_on > 0) g_ldp_vverts += dc.n_refs;
    return ld_vtx_convert();
}
/* Right after ld_eg_note_draw: the draw's vertices into the ring at g.vb_used (`bytes` of them), without the slots only the
 * pass writes when it takes the draw. 0: they could not be read (cannot happen: ld_vl_defer_ok). */
static __attribute__((noinline, cold)) void ld_vp_compare(u8* dst, u64 bytes)
{
    s_vp.n++;
    if (!ld_vlc_room(bytes)) return;
    rsx_vertex_fill_run_refs(dc.refs, s_vr.v0, s_vr.base, dc.n_refs);
    if (rsx_vertex_fetch_many(&dc.fetch_plan, dc.refs, dc.n_refs, s_vlc.buf) && !memcmp(dst, s_vlc.buf, (size_t)bytes)) return;
    if (++s_vp.bad <= 12) fprintf(stderr, "[vtx-pos] MISMATCH %lld frame %u: %u vertices from %u, base %u%c", s_vp.bad, g_ld_frames, dc.n_refs, s_vr.v0, s_vr.base, 10);
    memcpy(dst, s_vlc.buf, (size_t)bytes);
}
/* LD_VTX_LIST=2: the helper's list in the ring against the draw thread's own conversion. */
static __attribute__((noinline, cold)) void ld_vlist_compare(const rsx_vertex_layout_plan* L, u32 skip)
{
    ld_vh_join();
    s_vh.lchk++;
    if (!ld_vtx_convert()) return;
    u8* const ring = g.vb_mapped + g.vb_used;
    u32 bad = 0;
    for (u32 v = 0; v < dc.n_refs; v++)
        for (u32 s = 0; s < L->count; s++)
            if (!((skip >> s) & 1u) && memcmp(ring + (size_t)v * L->stride + s * 16u, dc.compact_verts + (size_t)v * L->stride + s * 16u, 16) && !bad++ && s_vh.lbad < 12)
                fprintf(stderr, "[vtx-list] MISMATCH frame %u: vertex %u of %u, slot %u of %u (left out 0x%X)%c", g_ld_frames, v, dc.n_refs, s, L->count, skip, 10);
    if (bad) { s_vh.lbad++; memcpy(ring, dc.compact_verts, (size_t)dc.n_refs * L->stride); }
}
static int ld_vl_upload(const rsx_vertex_layout_plan* L, u64 bytes)
{
    s_vl.defer = 0;
    if (s_vp.on) {   /* LD_VTX_POS */
        const int m = g_ld_vtx_pos;
        u8* const dst = g.vb_mapped + g.vb_used;
        s_vp.on = 0;
        if (g_ldp_on > 0) g_ldp_vverts += dc.n_refs;
        if (m != 2 && bytes == (u64)dc.n_refs * 16u && ld_vh_take(1u, 16u, dst, m >= 3 ? (u32)m * 64u : 512u)) {   /* LD_VTX_HELP */
            s_vp.draws++; s_vp.verts += dc.n_refs;
            return 1;
        }
        LD_NEST_B(t_vp);
        const int done = bytes == (u64)dc.n_refs * 16u &&
            rsx_vertex_fetch_pos_nt(&dc.fetch_plan, s_vr.v0, s_vr.base, dc.n_refs, dst, m >= 3 ? (u32)m * 64u : 512u);
        if (!done) {
            s_vp.plain++;
            if (!ld_vtx_convert()) return 0;
            gg2_vcopy(dst, dc.compact_verts, (size_t)bytes);
        } else {
            s_vp.draws++; s_vp.verts += dc.n_refs;
            if (__builtin_expect(m == 2, 0)) ld_vp_compare(dst, bytes);
        }
        LD_NEST_E(8, t_vp);
        return 1;
    }
    u32 skip = 0;
    if (s_eg.cur) {
        const int s4 = L->slot_by_attr[4], s5 = L->slot_by_attr[5], s8 = L->slot_by_attr[8];
        const int s14 = L->slot_by_attr[14], s15 = L->slot_by_attr[15];
        if (s8 >= 0) skip |= 1u << s8;
        if (s14 >= 0) skip |= 1u << s14;
        if (s15 >= 0) skip |= 1u << s15;
        if (s_eg.last_nt && s4 >= 0) {   /* (the third shader's own test: EG_FLAG_NT and a slot 4) */
            if (s5 >= 0) skip |= 1u << s5;
            s_vl.nt++;
            if (s_vr.on) s_vl.nt_run += dc.n_refs;
        }
        s_vl.taken++;
        s_vl.verts += dc.n_refs;
        s_vl.left += (long long)dc.n_refs * __builtin_popcount(skip);
    } else
        s_vl.whole++;
    dc.fetch_plan.skip = skip;
    if (!s_vl.chk && bytes == (u64)dc.n_refs * L->stride && ld_vh_take(2u, L->stride, g.vb_mapped + g.vb_used, 0)) {   /* LD_VTX_HELP */
        dc.fetch_plan.skip = 0;
        if (__builtin_expect(g_ld_vtx_list == 2 && !s_vr.on, 0)) ld_vlist_compare(L, skip);
        if (g_ldp_on > 0) { g_ldp_vverts += dc.n_refs; g_ldp_vbytes += (long long)bytes; }
        s_vl.skipped = skip;
        s_vl.bytes = (u32)bytes;
        return 1;
    }
    LD_NEST_B(t_vf);
    const int fok = ld_vtx_convert();
    LD_NEST_E(8, t_vf);
    dc.fetch_plan.skip = 0;
    if (g_ldp_on > 0) g_ldp_vverts += dc.n_refs;
    if (!fok) return 0;
    if (__builtin_expect(s_vl.chk, 0)) {
        if (!ld_vlc_compare(skip, 1, "vtx-skip", &s_vlc.vl_n, &s_vlc.vl_bad)) return 0;
        const u32 stride = L->stride;
        for (u32 s = 0; s < L->count; s++)
            for (u32 v = 0; ((skip >> s) & 1u) && v < dc.n_refs; v++) {
                u32* o = (u32*)(dc.compact_verts + (size_t)v * stride + s * 16u);
                o[0] = o[1] = o[2] = o[3] = LD_VL_POISON;
            }
    }
    LD_NEST_B(t_vc);
    gg2_vcopy(g.vb_mapped + g.vb_used, dc.compact_verts, (size_t)bytes);
    LD_NEST_E(9, t_vc);
    if (g_ldp_on > 0) g_ldp_vbytes += (long long)bytes;
    s_vl.skipped = skip;
    s_vl.bytes = (u32)bytes;
    return 1;
}
/* The pass took the draw, slots were left out of the ring, and the draw is bound from the ring all the same. */
static __attribute__((noinline, cold)) void ld_vl_late(void)
{
    s_vl.skipped = 0;
    s_vl.late++;
    if (s_eg.cur_off != g.vb_used) return;   /* (the rings began again under the draw: not its vertices either way) */
    ld_vh_join();   /* (LD_VTX_HELP: the half that was left out is still being written) */
    if (ld_vtx_convert()) gg2_vcopy(g.vb_mapped + g.vb_used, dc.compact_verts, s_vl.bytes);
}

/* ld_eg_vb, the vertex buffer a draw binds: when it is the ring's, the ring has the whole draw. */
static inline D3D12_GPU_VIRTUAL_ADDRESS ld_vl_vb(D3D12_GPU_VIRTUAL_ADDRESS va)
{
    const D3D12_GPU_VIRTUAL_ADDRESS r = ld_eg_vb(va);
    if (__builtin_expect(r == va && s_vl.skipped != 0, 0)) ld_vl_late();
    return r;
}

/* With the walker's other 5 s lines. */
static void ld_vtx_late_report(void)
{
    static int st_vl = -1, st_vr = -1;
    if (st_vl < 0) {
        const char* e = getenv("GOWA_EDGE_GPU_SKIP_STATS"); st_vl = e && *e && *e != '0';
        e = getenv("LD_VTX_RUN_STATS"); st_vr = e && *e && *e != '0';
    }
    ld_vh_report();   /* [vtx-help] */
    static int st_vp = -1;
    if (st_vp < 0) { const char* e = getenv("LD_VTX_POS_STATS"); st_vp = e && *e && *e != '0'; }
    static long long p[5];
    if (st_vp || g_ld_vtx_pos == 2 || s_vp.bad != p[4])
        fprintf(stderr, "[vtx-pos] per 5s (LD_VTX_POS=%d): %lld draws, %lld vertices straight into the ring, %lld not; compared %lld, mismatches %lld (total %lld)%c",
                g_ld_vtx_pos, s_vp.draws - p[0], s_vp.verts - p[1], s_vp.plain - p[2], s_vp.n - p[3], s_vp.bad - p[4], s_vp.bad, 10);
    p[0] = s_vp.draws; p[1] = s_vp.verts; p[2] = s_vp.plain; p[3] = s_vp.n; p[4] = s_vp.bad;
    static long long l[14], r[5];
    const long long lost = s_eg.dropped;
    if (st_vl || g_ld_eg_skip == 2 || s_vlc.vl_bad != l[10] || s_vl.late != l[6] || lost != l[11])
        fprintf(stderr, "[vtx-skip] per 5s (GOWA_EDGE_GPU_SKIP=%d): %lld draws of EDGE's vertex waited; %lld taken by the lighting pass (%lld with "
                        "the transform, %lld vertices of those in runs), %lld vertices, %lld slot values not converted; converted whole: not taken %lld, before a ring "
                        "flush %lld, at the bind %lld; did not wait: a diagnostic %lld, unmapped array %lld, no such slot %lld; segments "
                        "lost by the pass %lld; compared %lld, mismatches %lld (total %lld)%c",
                g_ld_eg_skip, s_vl.waited - l[0], s_vl.taken - l[1], s_vl.nt - l[2], s_vl.nt_run - l[13], s_vl.verts - l[3], s_vl.left - l[4], s_vl.whole - l[5],
                s_vl.flush - l[12], s_vl.late - l[6], s_vl.no_diag - l[7], s_vl.no_plan - l[8], s_vl.no_slot - l[9], lost - l[11],
                s_vlc.vl_n, s_vlc.vl_bad - l[10], s_vlc.vl_bad, 10);
    l[0] = s_vl.waited; l[1] = s_vl.taken; l[2] = s_vl.nt; l[3] = s_vl.verts; l[4] = s_vl.left; l[5] = s_vl.whole; l[12] = s_vl.flush; l[13] = s_vl.nt_run;
    l[6] = s_vl.late; l[7] = s_vl.no_diag; l[8] = s_vl.no_plan; l[9] = s_vl.no_slot; l[10] = s_vlc.vl_bad; l[11] = lost;
    const long long rb = s_vlc.vr_bad + s_vlc.vr_plan;
    if (st_vr || g_ld_vtx_run == 2 || rb != r[4])
        fprintf(stderr, "[vtx-run] per 5s (LD_VTX_RUN=%d): %lld draws, %lld vertices without a list of references; past the wrap %lld, lists "
                        "made after all %lld; compared %lld, mismatches %lld (total %lld)%c",
                g_ld_vtx_run, s_vr.draws - r[0], s_vr.verts - r[1], s_vr.wrap - r[2], s_vr.lists - r[3], s_vlc.vr_n, rb - r[4], rb, 10);
    r[0] = s_vr.draws; r[1] = s_vr.verts; r[2] = s_vr.wrap; r[3] = s_vr.lists; r[4] = rb;
}
