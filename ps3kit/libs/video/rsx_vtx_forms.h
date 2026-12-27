/* LD_VTX_FORMS=1 (v01.08, diagnostic, off): which form a draw's vertices take and how many of them were converted before.
 * Included once into rsx_live_draw.c, before fetch_batches_hoisted. A line a form every 5 s, [vtx-forms]:
 *   pos    one run, positions only (the helper's kind 1)      run    one run, whole vertices
 *   list   indexed, one conversion for each different index   arrays not indexed        other  (inline, several batches)
 * "again": the same arrays, elements and layout as an earlier draw of this frame; "last": as a draw of the frame before, and
 * "same" of those with the same bytes (=2 only: it reads all of attribute 0's). "wide": elements from the first to the last. */
static struct { long long d, src, n, wide, bytes, again_d, again_n, last_d, last_n, same_n, local, tsc, lay; } s_vf[5];
static int ld_vf_on(void) { static int on = -1; if (on < 0) { const char* e = getenv("LD_VTX_FORMS"); on = e ? atoi(e) : 0; } return on; }
static struct { u64 key, hash; u32 frame; } s_vf_tab[1u << 15];
static struct { u64 lay; u32 n; long long v; } s_vf_lay[64];
static u32 vf_be32(const u8* p) { u32 v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
static __attribute__((noinline, cold)) void ld_vf_note(const rsx_vertex_layout_plan* L, int run)
{
    const int c = dc.inl ? 4 : dc.n_idx ? (run ? (L->count == 1 ? 0 : 1) : 2) : dc.n_arr == 1 ? 3 : 4;
    const rsx_vertex_fetch_attr* a = &dc.fetch_plan.attr[L->attrs[0]];
    s_vf[c].d++; s_vf[c].src += dc.n_source_refs; s_vf[c].n += dc.n_refs; s_vf[c].bytes += (long long)dc.n_refs * L->stride;
    if (ld_vf_on() == 3 && g_ld_frames == 3900u && dc.n_idx) {   /* where one draw's indices and vertices lie, and the next one's */
        rsx_dsp_index_array ia; rsx_dsp_get_index_array(&g.rsx, &ia);
        fprintf(stderr, "[vf5] c%d idx %u:%08X +%u (%u batches) vtx %u:%08X first %u last %u stride %u n %u fifo %X%c", c, ia.location, (u32)(ia.offset + dc.idx[0].first * 2u), dc.n_source_refs, dc.n_idx,
                a->desc.location, a->desc.offset, a->stable_first, a->stable_last, a->stride, dc.n_refs, g_gcm_walk_line.method_ea, 10);
    }
    if (ld_vf_on() == 3 && g_ld_frames >= 3900u && g_ld_frames < 3902u && c == 4) {   /* =3: what the small draws are */
        char t[256]; int o = 0;
        for (u32 sl = 0; sl < L->count && sl < 4 && o < 200; sl++) {
            const rsx_vertex_fetch_attr* f = &dc.fetch_plan.attr[L->attrs[sl]];
            o += snprintf(t + o, sizeof t - (size_t)o, " a%u type %u size %u stride %u freq %u loc %u off %X |", L->attrs[sl], f->desc.type, f->desc.size, f->stride, f->desc.frequency, f->desc.location, f->desc.offset);
        }
        fprintf(stderr, "[vf3] f %u prim %u arr %u idx %u inl %d refs %u ids %u %u %u |%s", g_ld_frames, g.rsx.current_primitive, dc.n_arr, dc.n_idx, dc.inl ? 1 : 0, dc.n_refs,
                dc.refs[0].vertex_id, dc.refs[1].vertex_id, dc.refs[2].vertex_id, t);
        static u32 nd; extern uint8_t* vm_base;
        if (dc.inl && dc.n_refs == 3 && nd < 60) {   /* the words around it */
            nd++;
            const u32 ea = g_gcm_walk_line.method_ea; char w[1400]; int k = 0;
            for (int i = -16; i < 40; i++) k += snprintf(w + k, sizeof w - (size_t)k, " %08X%s", vf_be32(vm_base + ea + i * 4), i == 0 ? "*" : "");
            fprintf(stderr, "[vf4] get %X ea %X:%s%c", g_gcm_walk_line.getoff, ea, w, 10);
        }
        float v[4 * 16]; memset(v, 0, sizeof v);
        if (L->stride <= 64) for (u32 i = 0; i < 3 && i < dc.n_refs; i++) { rsx_vertex_fetch_one(&dc.fetch_plan, &dc.refs[i], (u8*)v); fprintf(stderr, " (%g %g %g %g)", v[0], v[1], v[2], v[3]); }
        fprintf(stderr, " cmask %08X targets %X depth %X write %X func %X stencil %X alpha %X blend %X surf %08X zoff %08X fp %08X cull %X frontface %X%c", rsx_dsp_reg(&g.rsx, M_COLOR_MASK), rsx_dsp_reg(&g.rsx, 0x0220u), rsx_dsp_reg(&g.rsx, M_DEPTH_TEST_ENABLE),
                rsx_dsp_reg(&g.rsx, M_DEPTH_WRITE), rsx_dsp_reg(&g.rsx, 0x0A6Cu), rsx_dsp_reg(&g.rsx, M_STENCIL_TEST_ENABLE), rsx_dsp_reg(&g.rsx, 0x0304u), rsx_dsp_reg(&g.rsx, 0x0310u),
                rsx_dsp_reg(&g.rsx, 0x0210u), rsx_dsp_reg(&g.rsx, 0x0214u), rsx_dsp_reg(&g.rsx, 0x08E4u), rsx_dsp_reg(&g.rsx, 0x183Cu), rsx_dsp_reg(&g.rsx, 0x1834u), 10);
    }
    if (!a->stable_base) return;
    s_vf[c].wide += a->stable_last - a->stable_first + 1u; s_vf[c].local += a->desc.location == 0 ? dc.n_refs : 0;
    u64 k = ld_mix64(L->mask, (u64)(uintptr_t)a->stable_base); k = ld_mix64(k, ((u64)a->stable_first << 32) | a->stable_last); k = ld_mix64(k, dc.n_refs);
    if (dc.n_idx) { rsx_dsp_index_array ia; rsx_dsp_get_index_array(&g.rsx, &ia); k = ld_mix64(k, (u64)ia.offset + dc.idx[0].first * 2ull); }
    u64 h = 0;
    if (ld_vf_on() >= 2) h = ld_vrc_hash(a->stable_base, (a->stable_last - a->stable_first) * a->stride + a->elem_size);
    for (u32 i = 0, p = (u32)(k >> 40); i < 16; i++, p++) {
        p &= (1u << 15) - 1u;
        if (s_vf_tab[p].key != k && s_vf_tab[p].key && s_vf_tab[p].frame + 2u > g_ld_frames) continue;
        if (s_vf_tab[p].key == k && s_vf_tab[p].frame == g_ld_frames) { s_vf[c].again_d++; s_vf[c].again_n += dc.n_refs; break; }
        if (s_vf_tab[p].key == k && s_vf_tab[p].frame + 1u == g_ld_frames) {
            s_vf[c].last_d++; s_vf[c].last_n += dc.n_refs;
            if (h && s_vf_tab[p].hash == h) s_vf[c].same_n += dc.n_refs;
        }
        s_vf_tab[p].key = k; s_vf_tab[p].frame = g_ld_frames; s_vf_tab[p].hash = h;
        break;
    }
    if (c == 2) {   /* the layouts of the lists */
        const u64 lay = L->mask | ((u64)a->stride << 32) | ((u64)a->desc.type << 48) | ((u64)a->desc.size << 52);
        for (u32 i = 0; i < 64; i++) if (s_vf_lay[i].lay == lay || !s_vf_lay[i].lay) { s_vf_lay[i].lay = lay; s_vf_lay[i].n++; s_vf_lay[i].v += dc.n_refs; break; }
    }
}
static void ld_vf_report(void)
{
    if (!ld_vf_on()) return;
    static const char* const nm[5] = { "pos", "run", "list", "arrays", "other" };
    for (int c = 0; c < 5; c++) if (s_vf[c].d)
        fprintf(stderr, "[vtx-forms] %-6s %lld draws, %lld references, %lld vertices (%lld in local memory), wide %lld, %lld MB; again in the frame %lld draws "
                        "%lld vertices; as in the last frame %lld draws %lld vertices, same bytes %lld%c", nm[c], s_vf[c].d, s_vf[c].src, s_vf[c].n, s_vf[c].local, s_vf[c].wide,
                s_vf[c].bytes >> 20, s_vf[c].again_d, s_vf[c].again_n, s_vf[c].last_d, s_vf[c].last_n, s_vf[c].same_n, 10);
    for (u32 i = 0; i < 64 && s_vf_lay[i].lay; i++) if (s_vf_lay[i].n > 200)
        fprintf(stderr, "[vtx-forms]   list layout mask %04X stride %u type %u size %u: %u draws, %lld vertices%c", (u32)s_vf_lay[i].lay, (u32)(s_vf_lay[i].lay >> 32) & 0xFFFFu,
                (u32)(s_vf_lay[i].lay >> 48) & 15u, (u32)(s_vf_lay[i].lay >> 52) & 15u, s_vf_lay[i].n, s_vf_lay[i].v, 10);
    memset(s_vf, 0, sizeof s_vf); memset(s_vf_lay, 0, sizeof s_vf_lay);
}
