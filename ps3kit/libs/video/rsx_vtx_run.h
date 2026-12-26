/* LD_VTX_RUN (v00.99; default on): a range-form draw without its list of references. Included once into rsx_live_draw.c,
 * before the index passes; the rest of it (what needs the draw path's other switches) is in rsx_vtx_late.h.
 *
 * An indexed draw in the vertex-range form converts the vertices lo .. hi, and until now the walker wrote that down as
 * dc.refs, 8 bytes a vertex ({ lo + i, base }), read the list to find its first and last element
 * (rsx_vertex_fetch_plan_prepare) and read it again to see that it is one run (rsx_vtx_refs_run). Now the run is kept as
 * it is (s_vr: v0, base; the count is dc.n_refs) and the plan and the conversion are asked for it directly
 * (rsx_vertex_fetch_plan_prepare_run, rsx_vertex_fetch_run: the same plan, the same bytes). Elements 0 and n - 1 of
 * dc.refs are still written, as some paths look at them.
 * The list is made as before when an element passes the 20-bit wrap, when the range form is given up
 * (ld_range_plan_ok), for a DRAW_ARRAYS batch, and for every draw while something that reads dc.refs elsewhere is on
 * (LD_VTX_ASYNC, LD_VTX_RAW, W_VDIRECT, GP_PULL, GG2_CEIL_EDGEFREE, LD_VTX_VERIFY, LD_VTX_BATCH=0, the draw diagnostics)
 * or LD_VTX_FAST / LD_VTX_SIMD is off: ld_vrun_begin.
 * LD_VTX_RUN=0: the list, as before. =2: the list is made too, and the plan and every converted byte compared with what it
 * gives; a difference is counted, printed and the list's result used. [vtx-run] every 5 s with =2, with
 * LD_VTX_RUN_STATS=1, or when a comparison failed. The lab may change g_ld_vtx_run at any time: it is read once a draw. */
volatile int g_ld_vtx_run = -1;   /* -1 not read yet, 0 off, 1 on, 2 on and compared */
static struct __attribute__((aligned(64))) {
    int want;                     /* this draw may keep a run (ld_vrun_begin) */
    int on;                       /* its references are { v0 + i, base }, i < dc.n_refs, and dc.refs holds only the two ends */
    int chk;                      /* ...and are compared with the list (=2) */
    int gate;                     /* what is fixed at start-up: 0 not looked at yet, 1 runs may be kept, -1 not */
    u32 v0, base;
    long long draws, verts;       /* kept as runs */
    long long wrap, lists;        /* a run past the 20-bit wrap; lists made after all */
} s_vr __attribute__((used));       /* (the walker's own cache lines) */

/* The run { v0 + i, base }, i < n, kept instead of a list (dc.refs has room for n). 0: make the list. */
static inline int ld_vrun_take(u32 v0, u32 base, u32 n)
{
    if (!s_vr.want) return 0;
    if (!rsx_vertex_run_fits(v0, base, n)) { s_vr.wrap++; return 0; }
    dc.refs[0].vertex_id = v0; dc.refs[0].base_index = base;
    dc.refs[n - 1u].vertex_id = v0 + (n - 1u); dc.refs[n - 1u].base_index = base;
    s_vr.on = 1; s_vr.v0 = v0; s_vr.base = base;
    s_vr.draws++; s_vr.verts += n;
    return 1;
}
