/* EDGE's normal/tangent transform on the GPU (edge-gpu3, GOWA_EDGE_GPU_NT; host/spu/edge_gpu_light.c): the lifted 0xF538
 * and 0xBBC8 (otavix's natives at their loop and entry, the hooks F538/NT and BBC8/NT at their entries), 0xA880 (the
 * hook A880/GPU) and 0x73E0 (the hook 73E0/GPU) of the EDGE module as the game builds it (gen_hooked.py: every hook of
 * tools/edge_hooks.py), in the SPU float mode, on synthetic rigid lit jobs; run_gpu_nt.sh builds it. Each trial, from
 * the same local store and registers, the stage driver's calls as its rigid path makes them (0xF538 on the normal from
 * 0x5A14 and on the tangent from 0x5A4C, in place, by the normal matrix at r1 + 0x20; 0xBBC8 on both from 0x5A64 and
 * 0x5A74 when r84 says the matrix's rows are not of unit length), then 0xA880, then 0x73E0:
 *   REF    everything off (mode 0): the SPU transforms, makes S, lights: the truth;
 *   TAKE   mode 2, bin and nt on: the four calls return at once (r1, r80-r127 and the exit as REF's, the local store
 *          untouched), 0xA880 skips its loop, 0x73E0's hook takes the job: id 27 = the untransformed tangent, the record
 *          with EGL_FLAG_BIN | EGL_FLAG_NT whose block holds 0xF538's diagonals and the normalizations made. The pass's C
 *          reference (gpu_light_ref.h egl_nt_vertex: the normal through the output piece's I16N and the renderer's
 *          reading, at its bucket's middle; the tangent exact; then egl_light_vertex) against the truth: ids 28-30 as F16
 *          units, id 27's relative error, slots 4 and 5 in units of their packing against the output piece's packing of
 *          the SPU's transformed vectors; beside the binormal pass alone on the same jobs (the baseline: what is on now)
 *          and the transform with the normal exact (the diagonals' check: the record's block is 0xF538's matrix);
 *   LATE   the calls skipped, then the job not taken at 0x73E0 (the renderer not ready; the mode switched to 0): the four
 *          calls and 0xA880 run at the hook: the whole local store, r0 r1 r80-r127 and the exit as REF's, bit for bit;
 *   A880   the calls skipped, then 0xA880's loop not skipped (bin switched off): the calls run at its hook first: the
 *          local store and registers after 0xA880 as REF's;
 *   OUT    the calls skipped, then neither 0xA880 nor 0x73E0 (the output stage's hook 9080/NT): the local store as REF's
 *          after the four calls, every register as before the hook; with the matrix's bytes changed meanwhile (the
 *          driver's frame reused): the arrays as REF's, the bytes there as they were;
 *   ODD    the tangent's call with another matrix address: the normal's skipped call runs there, the tangent's runs
 *          itself: the arrays as REF's; a note left at the stage driver's entry (51D0/NT) is dropped untouched;
 *   CHECK  mode 1 with bin and nt on: nothing skipped, REF's state; the check's own comparison (the lab's "[egpu] check,
 *          the transform pass's reference" line, printed at the end) must give TAKE's figures;
 *   TRIM   GOWA_EDGE_GPU_TRIM on: the packer's trim offered once for the job taken, never for one not taken;
 *   WILD   every 5th trial the normals and tangents are random words (any exponent): OUT's late run must still be
 *          REF's, bit for bit.
 * TIME=1: the driver's four calls on a 256-vertex job, run and skipped.
 * Exit 0 when every structural check holds. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <xmmintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_gowa/gpu_light_ref.h"

/* ---- the SPU runtime, as much as the functions use ---- */
SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_ch_fast, g_spu_iojrn_ever, g_spu_drain_split;
uint32_t g_spu_depth_max;
const struct spu_iojrn_ops* spu_iojrn_tls(void) { return NULL; }
void spu_drain_call(spu_context* ctx, uint32_t ret)
{
    while (g_spu_trampoline_fn) {
        void (*f)(spu_context*) = g_spu_trampoline_fn;
        g_spu_trampoline_fn = NULL;
        f(ctx);
    }
    if ((ctx->pc & SPU_LS_MASK) != (ret & SPU_LS_MASK)) {
        fprintf(stderr, "drain: pc %05X, the return was to %05X\n", ctx->pc & SPU_LS_MASK, ret & SPU_LS_MASK);
        exit(3);
    }
}
void spu_indirect_branch(spu_context* ctx) { fprintf(stderr, "indirect branch to %05X\n", ctx->pc); exit(3); }
u128 spu_rdch(spu_context* ctx, uint32_t ch) { (void)ctx; fprintf(stderr, "rdch %u\n", ch); exit(3); }
void spu_wrch(spu_context* ctx, uint32_t ch, u128 v) { (void)ctx; (void)v; fprintf(stderr, "wrch %u\n", ch); exit(3); }
void spu_stop(spu_context* ctx) { fprintf(stderr, "stop at %05X\n", ctx->pc); exit(3); }
void spu_halt(spu_context* ctx) { fprintf(stderr, "halt at %05X\n", ctx->pc); exit(3); }
void spu_register_function(uint32_t a, void (*f)(spu_context*)) { (void)a; (void)f; }

/* ---- the renderer's side ---- */
volatile int g_ld_eg_want;
volatile int g_ld_eg_ready = 1;
volatile int g_ld_eg_diag;
volatile int g_ld_eg_bin_want;
volatile int g_ld_eg_bin_ready = 1;
volatile int g_ld_eg_nt_want;
volatile int g_ld_eg_nt_ready = 1;
int (*volatile g_ld_eg_lookup)(const unsigned char* v0, void* out, unsigned cap);
void rsx_eg_report(char* out, size_t size) { if (size) out[0] = 0; }

void edge_gpu_light_lab(const char* arg, char* out, size_t size);
void edge_native_lab(const char* arg, char* out, size_t size);
extern void jobmod_7868e9b847d1_e6D98_spu_func_0000F538(spu_context* ctx);
extern void jobmod_7868e9b847d1_e6D98_spu_func_0000BBC8(spu_context* ctx);
extern void jobmod_7868e9b847d1_e6D98_spu_func_0000A880(spu_context* ctx);
extern void jobmod_7868e9b847d1_e6D98_spu_func_000073E0(spu_context* ctx);
extern int edge_gpu_nt_9080(spu_context* ctx);
extern int edge_gpu_nt_51d0(spu_context* ctx);
extern int edge_gpu_trim_pl74(spu_context* ctx, uint32_t a28, uint32_t a29, uint32_t a30);

/* ---- the job ---- */
#define CTX 0x107A0u
#define A_ID1 0x12000u
#define A_ID3 0x14000u
#define A_ID4 0x16000u
#define A_27 0x18000u
#define A_28 0x1A000u
#define A_29 0x1C000u
#define A_30 0x1E000u
#define A_8TH 0x20000u
#define A_IDX 0x22000u
#define A_SET 0x24000u
#define A_SCR 0x26000u
#define A_M2 0x28000u        /* ODD: another place with the matrix's bytes */
#define STACK 0x3F000u
#define MAT (STACK + 0x20u)
#define LINK_A880 0x54F8u
#define LINK_73E0 0x55C0u
#define MAXV 512u

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static float frange(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xFFFFFF) / 16777216.0f; }
static void wr32(uint8_t* ls, uint32_t a, uint32_t v) { ls[a] = (uint8_t)(v >> 24); ls[a + 1] = (uint8_t)(v >> 16); ls[a + 2] = (uint8_t)(v >> 8); ls[a + 3] = (uint8_t)v; }
static uint32_t rd32(const uint8_t* ls, uint32_t a) { return ((uint32_t)ls[a] << 24) | ((uint32_t)ls[a + 1] << 16) | ((uint32_t)ls[a + 2] << 8) | ls[a + 3]; }
static void wrf(uint8_t* ls, uint32_t a, float f) { wr32(ls, a, egl_u(f)); }
static float rdf(const uint8_t* ls, uint32_t a) { return egl_f(rd32(ls, a)); }
static void splat(u128* r, uint32_t v) { for (int i = 0; i < 4; i++) r->_u32[i] = v; }

static void unit(float v[3])
{
    float l;
    do {
        v[0] = frange(-1, 1); v[1] = frange(-1, 1); v[2] = frange(-1, 1);
        l = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    } while (l < 0.05f || l > 1.0f);
    l = 1.0f / sqrtf(l);
    v[0] *= l; v[1] *= l; v[2] *= l;
}

typedef struct {
    uint32_t n, nv, nidx, n0, n1, n2, flags, inten, wild, norm, neg;
    float pos[MAXV][3];
    uint32_t nrm[MAXV][4], tan[MAXV][4];
    float lp[64][4], lc[64][4], ld[64][4];
    float mat[4][4];                             /* the normal matrix as the driver stores it at r1 + 0x20 */
    uint16_t idx[3 * 1024];
    uint8_t used[MAXV];
} job_t;

static void make_job(job_t* j, long trial, int wild)
{
    memset(j, 0, sizeof *j);
    j->wild = (uint32_t)wild;
    j->n = 8u + rnd() % (MAXV - 8u);
    if (trial % 7 == 0) j->n = 1u + rnd() % 24u;
    j->nv = (j->n + 7u) & ~7u;
    const float cx = frange(-200, 200), cy = frange(-20, 20), cz = frange(-200, 200), sz = frange(0.5f, 12.0f);
    for (uint32_t v = 0; v < j->n; v++) {
        j->pos[v][0] = cx + frange(-sz, sz); j->pos[v][1] = cy + frange(-sz, sz); j->pos[v][2] = cz + frange(-sz, sz);
        if (wild) {
            for (int k = 0; k < 4; k++) {
                uint32_t w = rnd() << 16 ^ rnd();
                const uint32_t r = rnd() % 16u;
                if (r == 0) w &= 0x807FFFFFu;
                else if (r == 1) w |= 0x7F800000u;
                else if (r == 2) w = 0;
                else if (r < 8) w = (w & 0x80FFFFFFu) | ((uint32_t)(120 + rnd() % 10) << 23);
                j->nrm[v][k] = w;
                j->tan[v][k] = rnd() << 16 ^ rnd();
            }
            continue;
        }
        float nn[3], t[3];
        unit(nn);
        for (int k = 0; k < 3; k++) j->nrm[v][k] = egl_u(nn[k]);
        j->nrm[v][3] = egl_u((rnd() & 1) ? 1.0f : -1.0f);
        unit(t);
        const float d = t[0] * nn[0] + t[1] * nn[1] + t[2] * nn[2];
        const float keep = (rnd() % 8 == 0) ? 0.9f : 1.0f;
        for (int k = 0; k < 3; k++) t[k] -= keep * d * nn[k];
        float l = t[0] * t[0] + t[1] * t[1] + t[2] * t[2];
        if (l < 1e-6f) { t[0] = nn[1]; t[1] = -nn[0]; t[2] = 0; l = t[0] * t[0] + t[1] * t[1]; }
        l = 1.0f / sqrtf(l);
        for (int k = 0; k < 3; k++) j->tan[v][k] = egl_u(t[k] * l);
        j->tan[v][3] = (rnd() & 3) ? 0u : egl_u(1.0f);
    }
    const uint32_t keep = 1u + rnd() % 100u;
    uint32_t pool[MAXV], np = 0;
    for (uint32_t v = 0; v < j->n; v++) if (rnd() % 100u < keep || np < 3) pool[np++] = v;
    const uint32_t ntri = 1u + rnd() % (np < 340u ? np : 340u);
    for (uint32_t t = 0; t < ntri; t++)
        for (int k = 0; k < 3; k++) {
            const uint32_t v = pool[rnd() % np];
            j->idx[j->nidx++] = (uint16_t)v;
            j->used[v] = 1;
        }
    do {
        j->n0 = rnd() % 4u; j->n1 = rnd() % 13u; j->n2 = rnd() % 5u;
        if (trial % 11 == 0) { j->n0 = rnd() % 8u; j->n1 = rnd() % 20u; j->n2 = rnd() % 8u; }
        if (trial % 13 == 0) { j->n0 = rnd() % 10u; j->n1 = 20u + rnd() % 31u; j->n2 = rnd() % 15u; }
    } while (j->n0 + j->n1 + j->n2 > 64u || j->n0 + j->n1 > 50u);
    const uint32_t nl = j->n0 + j->n1 + j->n2;
    for (uint32_t i = 0; i < nl; i++) {
        const float reach = frange(2.0f, 120.0f);
        j->lp[i][0] = cx + frange(-reach, reach); j->lp[i][1] = cy + frange(-reach, reach); j->lp[i][2] = cz + frange(-reach, reach);
        j->lp[i][3] = 1.0f / frange(3.0f, 150.0f);
        j->lc[i][0] = frange(0.0f, 3.0f); j->lc[i][1] = frange(0.0f, 3.0f); j->lc[i][2] = frange(0.0f, 3.0f);
        j->lc[i][3] = frange(-1.0f, 1.5f);
        if (rnd() % 16 == 0) j->lc[i][3] = 0.0f;
        unit(j->ld[i]);
        j->ld[i][3] = 0.0f;
    }
    j->flags = (rnd() & 1) ? 0x100u : 0u;
    j->inten = 64u + rnd() % 192u;
    /* the object matrix: a rotation (a random unit quaternion) with the rows scaled; the driver's normal matrix is
     * its rows over their squared lengths (w 0) and (0, 0, 0, +-1); r84 = 1 when the rows' lengths are not 1 */
    float q[4], l2 = 0;
    for (int k = 0; k < 4; k++) { q[k] = frange(-1, 1); l2 += q[k] * q[k]; }
    if (l2 < 1e-3f) { q[0] = 1; l2 = 1; }
    for (int k = 0; k < 4; k++) q[k] /= sqrtf(l2);
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    const float R[3][3] = { { 1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y) },
                            { 2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x) },
                            { 2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y) } };
    const int kind = (int)(trial % 4);   /* 0 a rotation; 1 scale near 1 (no normalization); 2 uniform; 3 not uniform */
    const float su = frange(0.3f, 3.0f);
    float sum = 0;
    for (int r = 0; r < 3; r++) {
        const float s = kind == 0 ? 1.0f : kind == 1 ? frange(0.997f, 1.003f) : kind == 2 ? su : frange(0.3f, 3.0f);
        float rl = 0;
        for (int c = 0; c < 3; c++) { const float m = R[r][c] * s; rl += m * m; j->mat[r][c] = m; }
        for (int c = 0; c < 3; c++) j->mat[r][c] /= rl;
        j->mat[r][3] = 0.0f;
        sum += fabsf(1.0f / rl - 1.0f);
    }
    j->neg = rnd() & 1;
    j->mat[3][0] = j->mat[3][1] = j->mat[3][2] = 0.0f;
    j->mat[3][3] = j->neg ? -1.0f : 1.0f;
    j->norm = sum > 0.01f;
}

static void load_job(spu_context* c, const job_t* j, const uint8_t* image, uint32_t image_size)
{
    uint8_t* ls = c->ls;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) wr32(ls, a, rnd());
    memcpy(ls + 0x4000, image, image_size);
    for (uint32_t v = 0; v < j->nv; v++) {
        const int live = v < j->n;
        for (int k = 0; k < 3; k++) wrf(ls, A_ID1 + 16 * v + 4 * k, live ? j->pos[v][k] : 0.0f);
        wrf(ls, A_ID1 + 16 * v + 12, 1.0f);
        for (int k = 0; k < 4; k++) wr32(ls, A_ID3 + 16 * v + 4 * k, live ? j->nrm[v][k] : 0u);
        for (int k = 0; k < 4; k++) wr32(ls, A_ID4 + 16 * v + 4 * k, live ? j->tan[v][k] : 0u);
    }
    for (uint32_t i = 0; i < j->nidx; i++) { ls[A_IDX + 2 * i] = (uint8_t)(j->idx[i] >> 8); ls[A_IDX + 2 * i + 1] = (uint8_t)j->idx[i]; }
    const uint32_t nl = j->n0 + j->n1 + j->n2, o0 = 0x90, o1 = 0x90 + 16 * nl, o2 = 0x90 + 32 * nl, o3 = 0x90 + 48 * nl;
    memset(ls + A_SET, 0, 0x90);
    wr32(ls, A_SET, o0); wr32(ls, A_SET + 4, o1); wr32(ls, A_SET + 8, o2); wr32(ls, A_SET + 12, o3);
    wr32(ls, A_SET + 0x10, j->n0); wr32(ls, A_SET + 0x14, j->n1); wr32(ls, A_SET + 0x18, j->n2);
    wr32(ls, A_SET + 0x20, nl); wr32(ls, A_SET + 0x24, 1); wr32(ls, A_SET + 0x28, nl);
    for (uint32_t i = 0; i < nl; i++)
        for (int k = 0; k < 4; k++) {
            wrf(ls, A_SET + o0 + 16 * i + 4 * k, j->lp[i][k]);
            wrf(ls, A_SET + o1 + 16 * i + 4 * k, j->lc[i][k]);
            wrf(ls, A_SET + o2 + 16 * i + 4 * k, j->ld[i][k]);
        }
    for (uint32_t i = 0; i < ((nl + 15u) & ~15u); i++) ls[A_SET + o3 + i] = 0;
    memset(ls + CTX, 0, 0x10);
    ls[CTX] = 0x87;
    const uint32_t arr[8] = { A_ID1, A_ID3, A_ID4, A_27, A_28, A_29, A_30, A_8TH };
    for (int k = 0; k < 8; k++) wr32(ls, CTX + 0x10 + 4 * k, arr[k]);
    static const uint8_t ids[16] = { 1, 3, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    memcpy(ls + CTX + 0x160, ids, 16);
    wr32(ls, CTX + 0x50, A_IDX); wr32(ls, CTX + 0x54, 0); wr32(ls, CTX + 0x58, A_SCR); wr32(ls, CTX + 0x5C, A_ID1);
    wr32(ls, CTX + 0x60, 0); wr32(ls, CTX + 0x64, A_ID3); wr32(ls, CTX + 0x68, A_ID4); wr32(ls, CTX + 0x6C, 0);
    ls[CTX + 0x190] = (uint8_t)(j->nidx >> 8); ls[CTX + 0x191] = (uint8_t)j->nidx;
    for (int r = 0; r < 4; r++) for (int k = 0; k < 4; k++) wrf(ls, MAT + 16 * r + 4 * k, j->mat[r][k]);
    /* the registers: the stage driver's (r81 the context, r84 the normalization, r86 the flags, r87 no attribute 20,
     * r89 the count, r92 the light set) and the rest random */
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = rnd();
    c->gpr[1]._u32[0] = STACK; c->gpr[1]._u32[1] = 0x3000; c->gpr[1]._u32[2] = 0; c->gpr[1]._u32[3] = 0;
    splat(&c->gpr[81], CTX); splat(&c->gpr[84], j->norm); splat(&c->gpr[86], j->flags | (j->neg ? 0x80000u : 0u));
    splat(&c->gpr[87], 0); splat(&c->gpr[89], j->n); splat(&c->gpr[92], A_SET);
    c->pc = 0x5A10; c->host_depth = 0; c->int_enable = 0; c->event_status = 0; c->event_mask = 0;
}

static void call_fn(spu_context* c, void (*fn)(spu_context*), uint32_t link)
{
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);
    const int32_t si = (int32_t)c->image_id;
    c->host_depth++;
    fn(c);
    SPU_CALL_END(c, link, si);
    _mm_setcsr(csr);
}
static int call_hook(int (*fn)(spu_context*), spu_context* c)
{
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);
    const int k = fn(c);
    _mm_setcsr(csr);
    return k;
}

/* the driver's rigid path from 0x5A0C: its registers before each call as its code makes them (B650 / B660: the
 * context's quadword at 0x60 rotated by 4 / 8; r6 = r1 + 32; r3 = r89; 0xBBC8: r3 the array's register, r4 = r89) */
static void driver_calls(spu_context* c, uint32_t mat_tangent)
{
    const u128 q60 = spu_ls_read128(c, CTX + 0x60);
    const u128 nq = spu_rotqbyi(q60, 4), tq = spu_rotqbyi(q60, 8);
    const u128 r6 = spu_ai(c->gpr[1], 32);
    c->gpr[0] = spu_link(0x5A18); c->gpr[3] = c->gpr[89]; c->gpr[4] = nq; c->gpr[5] = nq; c->gpr[6] = r6;
    call_fn(c, jobmod_7868e9b847d1_e6D98_spu_func_0000F538, 0x5A18);
    c->gpr[0] = spu_link(0x5A50); c->gpr[3] = c->gpr[89]; c->gpr[4] = tq; c->gpr[5] = tq; c->gpr[6] = r6;
    if (mat_tangent) splat(&c->gpr[6], mat_tangent);
    call_fn(c, jobmod_7868e9b847d1_e6D98_spu_func_0000F538, 0x5A50);
    if (c->gpr[84]._u32[0] & 0xFFu) {
        c->gpr[0] = spu_link(0x5A68); c->gpr[3] = nq; c->gpr[4] = c->gpr[89];
        call_fn(c, jobmod_7868e9b847d1_e6D98_spu_func_0000BBC8, 0x5A68);
        c->gpr[0] = spu_link(0x5A78); c->gpr[3] = tq; c->gpr[4] = c->gpr[89];
        call_fn(c, jobmod_7868e9b847d1_e6D98_spu_func_0000BBC8, 0x5A78);
    }
}
/* ...then 0xA880 as the driver calls it at 0x54F0 (r3 the context, r4 the count) */
static void to_a880(spu_context* c, const job_t* j)
{
    splat(&c->gpr[0], LINK_A880);
    c->gpr[1]._u32[0] = STACK;
    splat(&c->gpr[3], CTX); splat(&c->gpr[4], j->n);
    c->pc = 0x54F0;
}
static void to_73e0(spu_context* c, const job_t* j)
{
    static const uint8_t ids[8] = { 1, 3, 4, 27, 28, 29, 30, 0 };
    memcpy(c->ls + CTX + 0x160, ids, 8);
    const uint32_t a8 = c->gpr[3]._u32[0];
    splat(&c->gpr[0], LINK_73E0);
    c->gpr[1]._u32[0] = STACK;
    splat(&c->gpr[3], CTX); splat(&c->gpr[4], A_27); splat(&c->gpr[5], A_28); splat(&c->gpr[6], A_29);
    splat(&c->gpr[7], A_30); splat(&c->gpr[8], 0); splat(&c->gpr[9], A_ID1); splat(&c->gpr[10], a8);
    splat(&c->gpr[11], j->n); splat(&c->gpr[12], A_SET); splat(&c->gpr[13], j->flags);
    splat(&c->gpr[14], egl_u((float)j->inten / 255.0f));
    c->pc = 0x5570;
}

static void make_rec(const job_t* j, egl_rec* r, uint32_t extra_flags)
{
    memset(r, 0, sizeof *r);
    r->n0 = j->n0; r->n1 = j->n1; r->n2 = j->n2; r->flags = j->flags | extra_flags;
    volatile float in = (float)j->inten / 255.0f;
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);
    for (uint32_t i = 0; i < j->n0 + j->n1 + j->n2; i++)
        for (int k = 0; k < 4; k++) {
            r->light[i][0][k] = j->lp[i][k];
            r->light[i][1][k] = (j->lc[i][k] == 0.0f || in == 0.0f) ? 0.0f : j->lc[i][k] * in;
            r->light[i][2][k] = j->ld[i][k];
        }
    _mm_setcsr(csr);
}

typedef struct { long long units[5], vals; uint32_t maxu; double max27rel; } hist_t;
static void hist_n(hist_t* h, uint32_t u)
{
    h->units[u == 0 ? 0 : u == 1 ? 1 : u < 4 ? 2 : u < 16 ? 3 : 4]++;
    h->vals++;
    if (u > h->maxu) h->maxu = u;
}
static void hist_print(const char* what, const hist_t* h, const char* unit)
{
    const double n = h->vals ? (double)h->vals : 1.0;
    printf("%s: %lld values: %.3f%% the same, %.3f%% 1 %s, %.3f%% 2-3, %.4f%% 4-15, %.4f%% 16+ (at most %u)", what, h->vals,
           100.0 * h->units[0] / n, 100.0 * h->units[1] / n, unit, 100.0 * h->units[2] / n, 100.0 * h->units[3] / n,
           100.0 * h->units[4] / n, h->maxu);
    if (h->max27rel > 0) printf("; id 27 largest relative error %.3g", h->max27rel);
    printf("\n");
}

/* how: 0 the pass with the transform (egl_nt_vertex on the normal through the I16N, the tangent from id 27); 1 the
 * binormal pass alone on REF's transformed vectors (the baseline, GOWA_EDGE_GPU_BIN as it is on now) */
static void compare(const job_t* j, const egl_rec* r, const egl_nt* t, const uint8_t* ref_ls, const uint8_t* tk_ls,
                    int how, hist_t* hl, hist_t* h4, hist_t* h5)
{
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr & ~0xE040u);   /* the GPU's arithmetic: round to nearest, no FTZ / DAZ */
    for (uint32_t v = 0; v < j->n; v++) {
        if (!j->used[v]) continue;
        float Nw[4], T[3], S[3], o4[4], o5[3], o27[3], o28[3], o29[3], o30[3];
        if (how == 0) {
            for (int k = 0; k < 4; k++) Nw[k] = egl_i16n_read(egl_i16n(rdf(tk_ls, A_ID3 + 16 * v + 4 * k)));
            for (int k = 0; k < 3; k++) T[k] = rdf(tk_ls, A_27 + 16 * v + 4 * k);
            egl_nt_vertex(t, Nw, T, S, o4, o5);
        } else {
            float N[4];
            for (int k = 0; k < 4; k++) N[k] = egl_bin_mid(egl_i16n_read(egl_i16n(rdf(ref_ls, A_ID3 + 16 * v + 4 * k))));
            for (int k = 0; k < 3; k++) T[k] = rdf(ref_ls, A_ID4 + 16 * v + 4 * k);
            egl_bin_s(N, T, S);
        }
        egl_light_vertex(r, j->pos[v], S, o27, o28, o29, o30);
        const float* const ref[3] = { o28, o29, o30 };
        const uint32_t arr[3] = { A_28, A_29, A_30 };
        for (int a = 0; a < 3; a++)
            for (int k = 0; k < 3; k++) hist_n(hl, egl_units(ref[a][k], egl_f16q(rdf(ref_ls, arr[a] + 16 * v + 4 * k))));
        for (int k = 0; k < 3; k++) {
            const float s = rdf(ref_ls, A_27 + 16 * v + 4 * k);
            const double e = fabs((double)o27[k] - s) / (fabs((double)s) > 1.0 ? fabs((double)s) : 1.0);
            if (e > hl->max27rel) hl->max27rel = e;
        }
        if (how == 0) {   /* slots 4 and 5 against the output piece's packing of REF's vectors, in their units */
            for (int k = 0; k < 4; k++) {
                const int32_t a = egl_i16n(rdf(ref_ls, A_ID3 + 16 * v + 4 * k));
                const int32_t b = (int32_t)lrintf(o4[k] * 32767.0f);
                hist_n(h4, (uint32_t)(a > b ? a - b : b - a));
            }
            for (int k = 0; k < 3; k++) {
                const float sc = k == 2 ? 511.0f : 1023.0f;
                const int32_t a = (int32_t)lrintf(egl_nt_cmp_spu(rdf(ref_ls, A_ID4 + 16 * v + 4 * k), k) * sc);
                const int32_t b = (int32_t)lrintf(o5[k] * sc);
                hist_n(h5, (uint32_t)(a > b ? a - b : b - a));
            }
        }
    }
    _mm_setcsr(csr);
}
/* the diagonals' check: the record's block on the exact untransformed vectors (no I16N) against REF's 0xF538 + 0xBBC8
 * results, largest relative error */
static double xf_check(const job_t* j, const egl_nt* t, const uint8_t* ref_ls)
{
    double worst = 0;
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr & ~0xE040u);
    for (uint32_t v = 0; v < j->n; v++) {
        float N[4], T[4], No[4], To[4];
        for (int k = 0; k < 4; k++) { N[k] = egl_f(j->nrm[v][k]); T[k] = k < 3 ? egl_f(j->tan[v][k]) : 0.0f; }
        egl_nt_xf(t, N, No);
        egl_nt_xf(t, T, To);
        if (t->norm & EGL_NT_NORM_N) egl_nt_norm(No);
        if (t->norm & EGL_NT_NORM_T) egl_nt_norm(To);
        for (int k = 0; k < 4; k++) {
            const double a = rdf(ref_ls, A_ID3 + 16 * v + 4 * k), e = fabs(a - No[k]) / (fabs(a) > 1 ? fabs(a) : 1);
            if (e > worst) worst = e;
            if (k < 3) {
                const double b = rdf(ref_ls, A_ID4 + 16 * v + 4 * k), f = fabs(b - To[k]) / (fabs(b) > 1 ? fabs(b) : 1);
                if (f > worst) worst = f;
            }
        }
    }
    _mm_setcsr(csr);
    return worst;
}

static int load_image(const char* path, uint8_t** img, uint32_t* size)
{
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    *img = (uint8_t*)malloc((size_t)n);
    *size = (uint32_t)n;
    const int ok = *img && fread(*img, 1, (size_t)n, f) == (size_t)n && n <= 0x10000;
    fclose(f);
    return ok;
}

static uint8_t s_ls0[SPU_LS_SIZE];
static u128 s_g0[128];
static void restart(spu_context* c)
{
    memcpy(c->ls, s_ls0, SPU_LS_SIZE);
    memcpy(c->gpr, s_g0, sizeof s_g0);
    c->pc = 0x5A10; c->host_depth = 0; c->int_enable = 0; c->event_status = 0; c->event_mask = 0;
}
static int regs_same(const spu_context* a, const spu_context* b, int with_r3)
{
    return !memcmp(&a->gpr[0], &b->gpr[0], 32) && (!with_r3 || !memcmp(&a->gpr[3], &b->gpr[3], 16)) &&
           !memcmp(&a->gpr[80], &b->gpr[80], 48 * 16) && (a->pc & SPU_LS_MASK) == (b->pc & SPU_LS_MASK);
}
static long first_diff(const uint8_t* x, const uint8_t* y, uint32_t lo, uint32_t hi)
{
    for (uint32_t i = lo; i < hi; i++) if (x[i] != y[i]) return (long)i;
    return -1;
}
static void lab(const char* a)
{
    static char out[8192];
    edge_gpu_light_lab(a, out, sizeof out);
}

int main(int argc, char** argv)
{
    const long trials = argc > 2 ? atol(argv[2]) : 2000;
    uint8_t* image = NULL;
    uint32_t image_size = 0;
    if (argc < 2 || !load_image(argv[1], &image, &image_size)) {
        fprintf(stderr, "usage: test_gpu_nt <jobmod_7868e9b847d1_e6D98.bin (the module's image)> [trials]\n");
        return 2;
    }
    spu_context* a = (spu_context*)calloc(1, sizeof(spu_context));
    spu_context* b = (spu_context*)calloc(1, sizeof(spu_context));
    static uint8_t ref_xf[SPU_LS_SIZE], ref_a880[SPU_LS_SIZE], ref_end[SPU_LS_SIZE];
    static u128 refg_xf[128], refg_a880[128];
    static spu_context refc;
    job_t* j = (job_t*)malloc(sizeof *j);
    if (!a || !b || !j) return 2;
    a->ls = a->ls_store;
    b->ls = b->ls_store;
    hist_t hl, h4, h5, hb;
    memset(&hl, 0, sizeof hl); memset(&h4, 0, sizeof h4); memset(&h5, 0, sizeof h5); memset(&hb, 0, sizeof hb);
    long trims = 0;
    long bad = 0, takes = 0, lates = 0, exact = 0, wild = 0, norms = 0;
    double xf_worst = 0;
    for (long t = 0; t < trials && bad < 8; t++) {
        const int is_wild = t % 5 == 4;
        wild += is_wild;
        make_job(j, t, is_wild);
        norms += j->norm;
        load_job(a, j, image, image_size);
        memcpy(s_ls0, a->ls, SPU_LS_SIZE);
        memcpy(s_g0, a->gpr, sizeof s_g0);

        /* REF */
        lab("nt 0"); lab("bin 0"); lab("0");
        driver_calls(a, 0);
        memcpy(ref_xf, a->ls, SPU_LS_SIZE);
        memcpy(refg_xf, a->gpr, sizeof refg_xf);
        to_a880(a, j);
        call_fn(a, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        memcpy(ref_a880, a->ls, SPU_LS_SIZE);
        memcpy(refg_a880, a->gpr, sizeof refg_a880);
        if (!is_wild) {
            to_73e0(a, j);
            call_fn(a, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
            memcpy(ref_end, a->ls, SPU_LS_SIZE);
            refc = *a;
        }
        lab("2"); lab("bin 1"); lab("nt 1"); lab("trim 1");

        /* OUT: skipped, then the output stage's hook */
        restart(b);
        driver_calls(b, 0);
        if (memcmp(b->ls, s_ls0, SPU_LS_SIZE)) { printf("trial %ld: the skipped calls changed the local store\n", t); bad++; }
        if ((b->pc & SPU_LS_MASK) != 0x5A78u && (b->pc & SPU_LS_MASK) != 0x5A50u) { printf("trial %ld: exit %05X\n", t, b->pc); bad++; }
        if (memcmp(&b->gpr[80], &refg_xf[80], 48 * 16) || memcmp(&b->gpr[1], &refg_xf[1], 16)) {
            printf("trial %ld: the skipped calls changed r1 or r80-r127\n", t); bad++;
        }
        {
            static u128 g[128];
            memcpy(g, b->gpr, sizeof g);
            const uint32_t pc = b->pc;
            (void)call_hook(edge_gpu_nt_9080, b);
            lates++;
            if (memcmp(b->ls, ref_xf, SPU_LS_SIZE)) {
                const long d = first_diff(b->ls, ref_xf, 0, SPU_LS_SIZE);
                printf("trial %ld%s: the output stage's late run: not REF's local store (first byte %05lX)\n", t,
                       is_wild ? " (any bits)" : "", d); bad++;
            } else exact++;
            if (memcmp(g, b->gpr, sizeof g) || b->pc != pc) { printf("trial %ld: the late run changed a register\n", t); bad++; }
        }
        /* OUT with the matrix's bytes changed meanwhile */
        restart(b);
        driver_calls(b, 0);
        for (uint32_t k = 0; k < 64; k += 4) wr32(b->ls, MAT + k, rnd());
        {
            uint8_t scr[64];
            memcpy(scr, b->ls + MAT, 64);
            (void)call_hook(edge_gpu_nt_9080, b);
            lates++;
            if (memcmp(b->ls + A_ID3, ref_xf + A_ID3, 16u * j->nv) || memcmp(b->ls + A_ID4, ref_xf + A_ID4, 16u * j->nv) ||
                memcmp(b->ls + MAT, scr, 64)) {
                printf("trial %ld: the late run with the matrix's place reused: wrong\n", t); bad++;
            } else exact++;
        }
        if (is_wild) continue;

        /* TAKE */
        restart(b);
        driver_calls(b, 0);
        to_a880(b, j);
        call_fn(b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        to_73e0(b, j);
        call_fn(b, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
        takes++;
        /* the packer's trim (GOWA_EDGE_GPU_TRIM): offered for this job's arrays, once */
        if (edge_gpu_trim_pl74(b, A_28, A_29, A_30) != 1 || edge_gpu_trim_pl74(b, A_28, A_29, A_30) != 0) {
            printf("trial %ld: the packer's trim was not offered once for the job taken\n", t); bad++;
        } else trims++;
        if ((b->pc & SPU_LS_MASK) != LINK_73E0) { printf("trial %ld: mode 2 did not return as the stage does\n", t); bad++; }
        if (memcmp(b->ls + A_27, s_ls0 + A_ID4, 16u * j->nv) || memcmp(b->ls + A_ID3, s_ls0 + A_ID3, 16u * j->nv) ||
            memcmp(b->ls + A_ID4, s_ls0 + A_ID4, 16u * j->nv)) {
            printf("trial %ld: taken: the arrays are not the untransformed ones (id 27 the tangent)\n", t); bad++;
        }
        {
            uint8_t v0[54];
            memset(v0, 0, sizeof v0);
            memcpy(v0, b->ls + A_ID1, 12);
            memcpy(v0 + 24, b->ls + A_27, 12);
            for (int k = 0; k < 9; k++) {
                const uint32_t hh = egl_half(rd32(b->ls, (k < 3 ? A_28 : k < 6 ? A_29 : A_30) + 4u * (uint32_t)(k % 3)));
                v0[36 + 2 * k] = (uint8_t)(hh >> 8); v0[37 + 2 * k] = (uint8_t)hh;
            }
            static uint8_t got[sizeof(egl_rec) + EGL_NT_BYTES];
            static egl_rec want;
            memset(got, 0, sizeof got);
            make_rec(j, &want, EGL_FLAG_BIN | EGL_FLAG_NT);
            const uint32_t rb = EGL_REC_BYTES(j->n0 + j->n1 + j->n2);
            const int n = g_ld_eg_lookup ? g_ld_eg_lookup(v0, got, sizeof got) : 0;
            egl_nt nt;
            memcpy(&nt, got + rb, sizeof nt);
            if (n != (int)(rb + EGL_NT_BYTES) || memcmp(got, &want, rb)) {
                printf("trial %ld: the lookup gave %d bytes, not the job's record with EGL_FLAG_NT\n", t, n); bad++;
            } else if (nt.norm != (j->norm ? EGL_NT_NORM_N | EGL_NT_NORM_T : 0u)) {
                printf("trial %ld: the record's normalizations %u, the driver's r84 %u\n", t, nt.norm, j->norm); bad++;
            } else {
                const double w = xf_check(j, &nt, ref_xf);
                if (w > xf_worst) xf_worst = w;
                if (w > 1e-4) { printf("trial %ld: the record's transform is not 0xF538's (relative error %.3g)\n", t, w); bad++; }
                compare(j, (const egl_rec*)got, &nt, ref_end, b->ls, 0, &hl, &h4, &h5);
                compare(j, (const egl_rec*)got, &nt, ref_end, b->ls, 1, &hb, NULL, NULL);
            }
        }

        /* LATE: not ready at 0x73E0 */
        restart(b);
        driver_calls(b, 0);
        to_a880(b, j);
        call_fn(b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        to_73e0(b, j);
        g_ld_eg_ready = 0;
        call_fn(b, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
        g_ld_eg_ready = 1;
        lates++;
        if (edge_gpu_trim_pl74(b, A_28, A_29, A_30) != 0) { printf("trial %ld: the trim offered for a job not taken\n", t); bad++; }
        if (memcmp(b->ls, ref_end, SPU_LS_SIZE) || !regs_same(b, &refc, 0)) {
            printf("trial %ld: skipped then not taken (not ready): not REF's state (first byte %05lX)\n", t,
                   first_diff(b->ls, ref_end, 0, SPU_LS_SIZE)); bad++;
        } else exact++;
        /* LATE: the mode switched to 0 before 0x73E0 */
        restart(b);
        driver_calls(b, 0);
        to_a880(b, j);
        call_fn(b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        to_73e0(b, j);
        lab("0");
        call_fn(b, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
        lab("2");
        lates++;
        if (memcmp(b->ls, ref_end, SPU_LS_SIZE) || !regs_same(b, &refc, 0)) {
            printf("trial %ld: skipped then mode 0: not REF's state (first byte %05lX)\n", t,
                   first_diff(b->ls, ref_end, 0, SPU_LS_SIZE)); bad++;
        } else exact++;
        /* A880: bin switched off after the calls: 0xA880's loop runs, the calls first */
        restart(b);
        driver_calls(b, 0);
        lab("bin 0");
        to_a880(b, j);
        call_fn(b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        lab("bin 1");
        lates++;
        {
            static spu_context tmp;
            memcpy(tmp.gpr, refg_a880, sizeof refg_a880);
            tmp.pc = LINK_A880;
            if (memcmp(b->ls, ref_a880, SPU_LS_SIZE) || !regs_same(b, &tmp, 1)) {
                printf("trial %ld: skipped then 0xA880's loop: not REF's state after it (first byte %05lX)\n", t,
                       first_diff(b->ls, ref_a880, 0, SPU_LS_SIZE)); bad++;
            } else exact++;
        }
        /* ODD: the tangent's call with the matrix at another place (the same bytes): the normal's call runs there */
        uint8_t m2_was[64];
        memcpy(m2_was, s_ls0 + A_M2, 64);
        restart(b);
        memcpy(b->ls + A_M2, b->ls + MAT, 64);
        memcpy(s_ls0 + A_M2, b->ls + MAT, 64);
        driver_calls(b, A_M2);
        if (memcmp(b->ls + A_ID3, ref_xf + A_ID3, 16u * j->nv) || memcmp(b->ls + A_ID4, ref_xf + A_ID4, 16u * j->nv)) {
            printf("trial %ld: out of order: the arrays are not REF's\n", t); bad++;
        }
        (void)call_hook(edge_gpu_nt_9080, b);
        if (memcmp(b->ls + A_ID3, ref_xf + A_ID3, 16u * j->nv) || memcmp(b->ls + A_ID4, ref_xf + A_ID4, 16u * j->nv)) {
            printf("trial %ld: out of order: a second run at the output stage\n", t); bad++;
        }
        /* a note left at the stage driver's entry: dropped, nothing run */
        restart(b);
        driver_calls(b, 0);
        (void)call_hook(edge_gpu_nt_51d0, b);
        (void)call_hook(edge_gpu_nt_9080, b);
        if (memcmp(b->ls, s_ls0, SPU_LS_SIZE)) { printf("trial %ld: a dropped note ran\n", t); bad++; }
        memcpy(s_ls0 + A_M2, m2_was, 64);
        /* CHECK: mode 1 with bin and nt on: nothing skipped */
        restart(b);
        lab("1");
        driver_calls(b, 0);
        to_a880(b, j);
        call_fn(b, jobmod_7868e9b847d1_e6D98_spu_func_0000A880, LINK_A880);
        to_73e0(b, j);
        call_fn(b, jobmod_7868e9b847d1_e6D98_spu_func_000073E0, LINK_73E0);
        lab("2");
        if (memcmp(b->ls, ref_end, SPU_LS_SIZE) || !regs_same(b, &refc, 0)) {
            printf("trial %ld: mode 1 with nt on: not REF's state (first byte %05lX)\n", t, first_diff(b->ls, ref_end, 0, SPU_LS_SIZE)); bad++;
        }
    }
    if (getenv("TIME")) {   /* the stage driver's four calls (the transform of both, the normalizations), off and on */
        for (int nz = 0; nz < 2; nz++) {
            make_job(j, 1, 0);
            j->n = 256; j->nv = 256; j->norm = (uint32_t)nz;
            load_job(a, j, image, image_size);
            memcpy(s_ls0, a->ls, SPU_LS_SIZE);
            memcpy(s_g0, a->gpr, sizeof s_g0);
            for (int mode = 0; mode < 2; mode++) {
                lab(mode ? "nt 1" : "nt 0");
                double best = 1e30;
                for (int rep = 0; rep < 30; rep++) {
                    struct timespec t0, t1;
                    clock_gettime(CLOCK_MONOTONIC, &t0);
                    for (int i = 0; i < 500; i++) {
                        memcpy(a->gpr, s_g0, sizeof s_g0);
                        driver_calls(a, 0);
                        if (mode) (void)call_hook(edge_gpu_nt_51d0, a);   /* (the note dropped: the next round skips again) */
                    }
                    clock_gettime(CLOCK_MONOTONIC, &t1);
                    const double ns = ((double)(t1.tv_sec - t0.tv_sec) * 1e9 + (double)(t1.tv_nsec - t0.tv_nsec)) / 500.0;
                    if (ns < best) best = ns;
                    memcpy(a->ls, s_ls0, SPU_LS_SIZE);
                }
                printf("the driver's calls on the normal and tangent (256 vertexes, %s): %s %.0f ns\n",
                       nz ? "with the normalizations" : "no normalization", mode ? "skipped (GOWA_EDGE_GPU_NT=1)" : "run",
                       best);
            }
        }
    }
    static char out[8192];
    edge_gpu_light_lab("", out, sizeof out);
    printf("%ld trials (%ld with any bits in the normals and tangents, %ld with the normalizations), %ld taken with the "
           "transform, %ld late runs (%ld exactly REF's state); structural failures: %ld; the packer's trim offered once for each job taken: %ld\n", trials, wild, norms, takes,
           lates, exact, bad, trims);
    printf("the record's transform (exact inputs, round to nearest) against 0xF538 + 0xBBC8: largest relative error %.3g\n",
           xf_worst);
    hist_print("ids 28-30, the transform pass's reference against the SPU", &hl, "F16 unit");
    hist_print("  the binormal pass alone on the same jobs (what is on now)", &hb, "F16 unit");
    hist_print("slot 4 (the normal, I16N) against the output piece's packing of the SPU's", &h4, "s16 unit");
    hist_print("slot 5 (the tangent, X11Y11Z10) against the output piece's packing of the SPU's", &h5, "field unit");
    printf("%s", out);
    return bad ? 1 : 0;
}
