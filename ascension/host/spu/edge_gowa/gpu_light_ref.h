/* EDGE's vertex lighting (module 218's 0x73E0) as the GPU pass computes it (v00.29, GOWA_EDGE_GPU): the C reference
 * of ps3kit/libs/video/rsx_edge_light_hlsl.h's compute shader, the same steps in the same order in plain float
 * arithmetic (round to nearest). host/spu/edge_gpu_light.c's check mode (GOWA_EDGE_GPU=1) runs it beside the SPU,
 * tests/test_gpu_light.c against the lifted stage, tests/gpu_light_d3d12.c against the shader.
 *
 * The stage, per vertex (rigaz29's map of it, docs/notes/2026-11-04-phase-2b-plan.md, checked against our lift):
 *  - V the position (id 1), S the binormal it reads (the pool's eighth array, made by 0xA880: id3.w * normalize(
 *    cross(id3, id4))). A skipped stage leaves S in id 27's slot of every vertex (an F32x3: exact through the output
 *    piece and the renderer's conversion), so the GPU starts from the stage's own S;
 *  - the first n0 + n1 lights of the set: C' = intensity x colour (in the record already), d = P.xyz - V,
 *    sq = ((dx^2 + 1e-4) + dy^2) + dz^2, rs = rsqrt(sq), L = the light's direction for the first n0, else d rs;
 *    t = 1 - min(sq rs P.w, 1), att = (t^2 (3 - 2t))^2 C'.w; the weight W = |att| min(|S.L / 2 + 1/2|, 1);
 *    A = sum L W, WS = 1e-4 + sum W;
 *  - id 27 = A / WS + V;
 *  - D = A rsqrt(((Ax^2 + 1e-4) + Ay^2) + Az^2); each light's C'.xyz att times min(D.L, 1) where D.L > 0: id 28 the
 *    sum of the positive parts, id 29 of the negative ones (as positive numbers);
 *  - id 30, the last n2 (0x6AC8): sum of (a^2 (3 - 2a))^2 C'.w C'.xyz, a = 1 - min(|d| P.w, 1), from 0.5 when the
 *    flags have 0x100; with no such light 0x6AC8 clears the array (0, whatever the flags);
 *  - the output piece packs ids 28-30 as F16 (toward zero, 0x7BFF above, 0 below 2^-15) and the renderer reads
 *    them back as floats (exponent 0 is a zero): egl_f16q is both steps.
 * The two rsqrt above are the SPU's estimate, fi(x, frsqest(x)) with no Newton step (~15 bits; egl_rsqrt_est, its
 * table rule as spu_helpers.h has it): a plain rsqrt there put ~10% of the F16 values 1 unit or more apart. 1 / WS
 * and the point lights' distance have a Newton step on the SPU: plain arithmetic here.
 * Not bit-exact: the SPU rounds toward zero (and fuses its multiply-adds). */
#ifndef GOWA_EDGE_GPU_LIGHT_REF_H
#define GOWA_EDGE_GPU_LIGHT_REF_H
#include <math.h>
#include <stdint.h>
#include <string.h>

#define EGL_MAX_LIGHTS 64u              /* v00.31 (32 before) */
#define EGL_MAX_N01 50u                 /* of them directional and spot (n0 + n1): the stage keeps two 96-byte records a
                                           light, 4800 bytes apart, so past 50 they overlap and its result is not this
                                           formula's (fn_000073E0_outer.h's G7O_LMAX; tests/test_gpu_light.c) */
#define EGL_EPS_BITS 0x38D1B717u        /* 1e-4, the stage's constant (r84) */

/* The record of one lit job as the GPU reads it, host order: n0 n1 n2 flags, then 48 bytes a light: its position
 * (w 1/radius), its colour times the job's intensity (w its weight), its direction (n0 lights; w unused). */
typedef struct egl_rec {
    uint32_t n0, n1, n2, flags;
    float light[EGL_MAX_LIGHTS][3][4];
} egl_rec;
#define EGL_REC_BYTES(n) (16u + 48u * (uint32_t)(n))

static inline float egl_f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline uint32_t egl_u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

/* The SPU's rsqrt estimate fi(x, frsqest(x)) for x > 0 (spu_helpers.h spu_frsqest + spu_fi_ref). The table: frsqest's
 * 13-bit base and 10-bit step by the exponent's parity and the fraction's top 5 bits. */
static const uint32_t egl_rsq_lut[64] = {
    0x350160, 0x34E954, 0x2F993D, 0x2F993D, 0x2AA523, 0x2AA523, 0x26190D, 0x26190D,
    0x21E4F9, 0x21E4F9, 0x1E00E9, 0x1E00E9, 0x1A5CD9, 0x1A5CD9, 0x16F8CB, 0x16F8CB,
    0x13CCC0, 0x13CCC0, 0x10CCB3, 0x10CCB3, 0x0E00AA, 0x0E00AA, 0x0B58A1, 0x0B58A1,
    0x08D498, 0x08D498, 0x067491, 0x067491, 0x043089, 0x043089, 0x020C83, 0x020C83,
    0x7FFDF4, 0x7FD1DE, 0x7859C8, 0x783DBA, 0x71559C, 0x71559C, 0x6AE57C, 0x6AE57C,
    0x64F561, 0x64F561, 0x5F7149, 0x5F7149, 0x5A4D33, 0x5A4D33, 0x55811F, 0x55811F,
    0x51050F, 0x51050F, 0x4CC8FE, 0x4CC8FE, 0x48D0F0, 0x48D0F0, 0x4510E4, 0x4510E4,
    0x4180D7, 0x4180D7, 0x3E24CC, 0x3E24CC, 0x3AF4C3, 0x3AF4C3, 0x37E8BA, 0x37E8BA
};
static inline float egl_rsqrt_est(float x)
{
    const uint32_t b = egl_u(x), e = (b >> 23) & 0xFFu;
    const uint32_t ex = e == 0 ? 0xFFu : 190u - (e + 1u) / 2u;               /* frsqest's exponent */
    const uint32_t est = egl_rsq_lut[(b >> 18) & 0x3Fu];                   /* its fraction: base, step */
    /* fi: m = (2^13 + base) 2^19 - step y, y the input's low 19 fraction bits; m / 2 in 32 bits (m < 2^33) */
    const uint32_t A = (1u << 13) | ((est >> 10) & 0x1FFFu), P = (est & 0x3FFu) * (b & 0x7FFFFu);
    const uint32_t m1 = (A << 18) - ((P + 1u) >> 1);
    const int low = !(m1 & 0x80000000u);                                     /* m < 2^32: one more bit */
    const uint32_t frac = (low ? m1 >> 7 : m1 >> 8) & 0x7FFFFFu, ex2 = ex - (uint32_t)low;
    return (ex == 0 || ex2 == 0) ? 0.0f : egl_f((ex2 << 23) | frac);
}

/* the output piece 0x74C580's F16 of a float's bits (otavix's pl_half) */
static inline uint32_t egl_half(uint32_t w)
{
    const uint32_t a = (w >> 16) & 0x7FFFu, s = (w >> 16) & 0x8000u;
    if (a < 0x3800u) return 0;
    if (a >= 0x4780u) return 0x7BFFu | s;
    return (((w - 0x38000000u) >> 13) & 0x7FFFu) | s;
}
/* the renderer's F16 to float (rsx_vertex_compact.c rsx_compact_be_f16: exponent 0 is a signed zero) */
static inline float egl_unhalf(uint32_t h)
{
    const uint32_t s = (h >> 15) << 31, e = (h >> 10) & 31u, m = h & 1023u;
    return egl_f(e == 0 ? s : e == 31 ? (s | 0x7F800000u | (m << 13)) : (s | ((e + 112u) << 23) | (m << 13)));
}
static inline float egl_f16q(float x) { return egl_unhalf(egl_half(egl_u(x))); }

/* ---- the mark a skipped stage leaves for the renderer: nine 14-bit numbers as the F16 values of ids 28-30 in
 * vertex 0 (+36..+53 of the 54-byte vertex, big-endian halves). A float the output piece packs as half h < 0x4000
 * is 0x38000000 + (h << 13). The halves: two magic numbers, the record's place in the ring / 16 (two), its
 * generation (two), a check of those four, two more magic numbers. ---- */
#define EGL_MARK_A 0x2A5Au
#define EGL_MARK_B 0x1C3Du
#define EGL_MARK_C 0x0F1Eu
#define EGL_MARK_D 0x3C2Du
static inline uint32_t egl_mark_check(const uint32_t h[9]) { return (h[2] ^ h[3] ^ h[4] ^ h[5] ^ 0x1234u) & 0x3FFFu; }
static inline void egl_mark_make(uint32_t rec16, uint32_t gen, uint32_t h[9])
{
    h[0] = EGL_MARK_A; h[1] = EGL_MARK_B;
    h[2] = rec16 & 0x3FFFu; h[3] = (rec16 >> 14) & 0x3FFFu;
    h[4] = gen & 0x3FFFu; h[5] = (gen >> 14) & 0x3FFFu;
    h[6] = egl_mark_check(h);
    h[7] = EGL_MARK_C; h[8] = EGL_MARK_D;
}
static inline float egl_mark_float(uint32_t h) { return egl_f(0x38000000u + ((h & 0x3FFFu) << 13)); }
/* vertex 0 as it went out: 1 and the record's place / 16 and generation, or 0 (no mark) */
static inline int egl_mark_read(const uint8_t* v0, uint32_t* rec16, uint32_t* gen)
{
    uint32_t h[9];
    for (int k = 0; k < 9; k++) h[k] = ((uint32_t)v0[36 + 2 * k] << 8) | v0[37 + 2 * k];
    if (h[0] != EGL_MARK_A || h[1] != EGL_MARK_B || h[7] != EGL_MARK_C || h[8] != EGL_MARK_D) return 0;
    for (int k = 2; k < 7; k++) if (h[k] > 0x3FFFu) return 0;
    if (h[6] != egl_mark_check(h)) return 0;
    *rec16 = h[2] | (h[3] << 14);
    *gen = h[4] | (h[5] << 14);
    return 1;
}

/* Light j (of the first n0 + n1) at V: its direction into L, its attenuation as the result (both passes make it so:
 * the shader keeps no per-light array, and neither does this). */
static inline float egl_light_term(const egl_rec* r, uint32_t j, const float V[3], float L[3])
{
    const float EPS = egl_f(EGL_EPS_BITS);
    const float* P = r->light[j][0];
    const float* C = r->light[j][1];
    const float* Q = r->light[j][2];
    const float dx = P[0] - V[0], dy = P[1] - V[1], dz = P[2] - V[2];
    const float sq = ((dx * dx + EPS) + dy * dy) + dz * dz;
    const float rs = egl_rsqrt_est(sq);
    if (j < r->n0) { L[0] = Q[0]; L[1] = Q[1]; L[2] = Q[2]; }
    else { L[0] = dx * rs; L[1] = dy * rs; L[2] = dz * rs; }
    float m = sq * rs * P[3];
    if (m > 1.0f) m = 1.0f;
    const float t = 1.0f - m;
    const float sm = t * t * (3.0f - 2.0f * t);
    return sm * sm * C[3];
}

/* ---- one vertex: V the position, S the binormal the stage reads. o27 as floats, o28-o30 as the F16 values the
 * renderer reads back. ---- */
static inline void egl_light_vertex(const egl_rec* r, const float V[3], const float S[3],
                                    float o27[3], float o28[3], float o29[3], float o30[3])
{
    const float EPS = egl_f(EGL_EPS_BITS);
    uint32_t n01 = r->n0 + r->n1, nall = n01 + r->n2;
    if (n01 > EGL_MAX_LIGHTS) n01 = EGL_MAX_LIGHTS;
    if (nall > EGL_MAX_LIGHTS) nall = EGL_MAX_LIGHTS;
    float A[3] = { 0.0f, 0.0f, 0.0f }, WS = EPS, L[3];
    for (uint32_t j = 0; j < n01; j++) {
        const float att = egl_light_term(r, j, V, L);
        float h = fabsf((S[0] * L[0] + S[1] * L[1] + S[2] * L[2]) * 0.5f + 0.5f);
        if (h > 1.0f) h = 1.0f;
        const float W = fabsf(att) * h;
        A[0] += L[0] * W; A[1] += L[1] * W; A[2] += L[2] * W;
        WS += W;
    }
    const float inv = 1.0f / WS;
    for (int k = 0; k < 3; k++) o27[k] = A[k] * inv + V[k];
    const float ra = egl_rsqrt_est(((A[0] * A[0] + EPS) + A[1] * A[1]) + A[2] * A[2]);
    const float D[3] = { A[0] * ra, A[1] * ra, A[2] * ra };
    float pos[3] = { 0.0f, 0.0f, 0.0f }, neg[3] = { 0.0f, 0.0f, 0.0f };
    for (uint32_t j = 0; j < n01; j++) {
        const float att = egl_light_term(r, j, V, L);
        const float nl = D[0] * L[0] + D[1] * L[1] + D[2] * L[2];
        const float l = nl > 0.0f ? (nl < 1.0f ? nl : 1.0f) : 0.0f;
        const float* C = r->light[j][1];
        for (int k = 0; k < 3; k++) {
            const float x = C[k] * att * l;
            if (x > 0.0f) pos[k] += x;
            else if (x < 0.0f) neg[k] -= x;
        }
    }
    float pt[3] = { 0.0f, 0.0f, 0.0f };
    if (r->n2) {
        const float base = (r->flags & 0x100u) ? 0.5f : 0.0f;
        pt[0] = pt[1] = pt[2] = base;
        for (uint32_t j = n01; j < nall; j++) {
            const float* P = r->light[j][0];
            const float* C = r->light[j][1];
            const float dx = P[0] - V[0], dy = P[1] - V[1], dz = P[2] - V[2];
            float m = sqrtf(dx * dx + dy * dy + dz * dz) * P[3];
            if (m > 1.0f) m = 1.0f;
            const float a = 1.0f - m;
            const float s = a * a * (3.0f - 2.0f * a);
            const float w = s * s * C[3];
            pt[0] += w * C[0]; pt[1] += w * C[1]; pt[2] += w * C[2];
        }
    }
    for (int k = 0; k < 3; k++) {
        o28[k] = egl_f16q(pos[k]);
        o29[k] = egl_f16q(neg[k]);
        o30[k] = egl_f16q(pt[k]);
    }
}

/* F16 units between two floats that are F16 values as the renderer reads them back (egl_f16q: no denormals, so 0 and
 * 2^-14 are neighbours; v00.31, before a value at that edge counted 1024), across zero by magnitude */
static inline uint32_t egl_units(float a, float b)
{
    const uint32_t ha = egl_half(egl_u(a)), hb = egl_half(egl_u(b));
    uint32_t ma = ha & 0x7FFFu, mb = hb & 0x7FFFu;
    ma = ma >= 0x400u ? ma - 0x3FFu : 0u;
    mb = mb >= 0x400u ? mb - 0x3FFu : 0u;
    return ((ha ^ hb) & 0x8000u) && (ma | mb) ? ma + mb : (ma > mb ? ma - mb : mb - ma);
}

/* ---- v00.36 (GOWA_EDGE_GPU_BIN, host/spu/edge_gpu_light.c): the binormal stage 0xA880 on the GPU too ----
 * A skipped 0xA880 leaves the eighth array unwritten; the job's id 27 then carries the tangent (id 4, F32x3, exact
 * through the output piece and the renderer), and the record's flags get EGL_FLAG_BIN (the job's flags are 24 bits:
 * the stage driver masks them, so bit 31 is free). The pass makes S itself from the normal as the renderer read it
 * (slot 4: the output piece's I16N, the walker's s16 / 32767) and that tangent, with 0xA880's steps:
 *     c = N x T (as p = N T.yzx, c = p - T N.yzx), n = c N.w, d = (n.x^2 + n.y^2) + n.z^2,
 *     S = d > 0x0DA2425F (as bits) ? n y2 : n,  y = frsqest/fi estimate of 1/sqrt(d), y2 = y + (1 - d y^2)(y / 2).
 * The normal's I16N is the one input that is not the SPU's own: the walker's value is the low end of the bucket the
 * piece's floor put it in (floor(x 32767.5 - 0.5) / 32767), so the pass takes the bucket's middle, (s16 + 1) / 32767.5
 * (egl_bin_mid): at most ~1.5e-5 from the SPU's normal per component. */
#define EGL_FLAG_BIN 0x80000000u

/* the output piece 0x74C580's I16N of a normal component (cflts(RZ(x 32767.5 - 0.5) x 2^16) >> 16, the SPU's float
 * mode: the product is exact in double, the sum's RZ by hand) and the renderer's reading of it (s16 / 32767, RN) */
static inline int32_t egl_i16n(float x)
{
    const double e = (double)x * 32767.5 - 0.5;              /* exact */
    float f = (float)e;
    if ((double)f != e && fabs((double)f) > fabs(e)) f = nextafterf(f, 0.0f);   /* toward zero */
    const double t = (double)f * 65536.0;
    const int32_t s = t >= 2147483648.0 ? INT32_MAX : t < -2147483648.0 ? INT32_MIN : (int32_t)t;
    return s >> 16;
}
static inline float egl_i16n_read(int32_t s16) { return (float)s16 / 32767.0f; }
/* the bucket's middle from the renderer's float (the pass's arithmetic: the s16 is exact in the float) */
static inline float egl_bin_mid(float w) { return (rintf(w * 32767.0f) + 1.0f) / 32767.5f; }

/* S from the normal (as the pass has it, w the handedness) and the tangent, the pass's steps in plain float */
static inline void egl_bin_s(const float N[4], const float T[3], float S[3])
{
    const float p0 = N[0] * T[1], p1 = N[1] * T[2], p2 = N[2] * T[0];
    const float c0 = p0 - T[0] * N[1], c1 = p1 - T[1] * N[2], c2 = p2 - T[2] * N[0];
    const float n0 = c1 * N[3], n1 = c2 * N[3], n2 = c0 * N[3];
    const float d = (n0 * n0 + n1 * n1) + n2 * n2;
    if (egl_u(d) > 0x0DA2425Fu && egl_u(d) < 0x7F800000u) {
        const float y = egl_rsqrt_est(d);
        const float u = 1.0f - d * (y * y);
        const float y2 = u * (y * 0.5f) + y;
        S[0] = n0 * y2; S[1] = n1 * y2; S[2] = n2 * y2;
    } else {
        S[0] = n0; S[1] = n1; S[2] = n2;
    }
}

/* ---- edge-gpu3 (GOWA_EDGE_GPU_NT, host/spu/edge_gpu_light.c): the normal/tangent transform on the GPU too ----
 * For a rigid lit job the GPU pass will light with EGL_FLAG_BIN, the stage driver's calls of 0xF538 on the normal and
 * the tangent (in place, by the normal matrix it built at r1 + 0x20: the object matrix's rows over their squared
 * lengths, w 0, and a fourth row (0, 0, 0, +-1)) and of 0xBBC8 normalizing them (only when the rows' scale is not 1)
 * are skipped. The output piece then packs the untransformed normal (slot 4, I16N) and id 27 carries the untransformed
 * tangent (exact). The record gets EGL_FLAG_NT and, after its lights (at EGL_REC_BYTES(n0 + n1 + n2)), the egl_nt
 * block: 0xF538's four rotated diagonals as its prologue makes them from that matrix,
 *     out[i] = v[i] A[i] + v[i+1] B[i] + v[i+2] C[i] + v[i+3] D[i]   (indexes mod 4; fm, then fma, fma, fma)
 * and which of the two 0xBBC8 calls the driver made (L = z^2 + (y^2 + x^2), xyz times the frsqest/fi estimate of
 * 1/sqrt(L), no Newton step, w as it is). The pass takes the normal at its I16N bucket's middle (egl_bin_mid, as the
 * binormal pass does), transforms both, normalizes as the driver would have, makes S from them (egl_bin_s), lights,
 * and writes slots 4 and 5 as the output piece would have packed the transformed vectors and the renderer read them
 * (I16N x4: s16 / 32767; X11Y11Z10: x / 1023, y / 1023, z / 511, w 1). */
#define EGL_FLAG_NT 0x40000000u
#define EGL_NT_NORM_N 1u                /* 0xBBC8 normalized the normal (the call at 0x5A64) */
#define EGL_NT_NORM_T 2u                /* ...the tangent (0x5A74) */
typedef struct egl_nt {
    float d[4][4];                      /* A B C D, host floats */
    uint32_t norm, pad_[3];
} egl_nt;
#define EGL_NT_BYTES 80u

/* 0xF538 by the diagonals, the pass's order (plain float) */
static inline void egl_nt_xf(const egl_nt* t, const float v[4], float o[4])
{
    for (int i = 0; i < 4; i++) {
        float m = v[i] * t->d[0][i];
        m = v[(i + 1) & 3] * t->d[1][i] + m;
        m = v[(i + 2) & 3] * t->d[2][i] + m;
        m = v[(i + 3) & 3] * t->d[3][i] + m;
        o[i] = m;
    }
}
/* 0xBBC8 on one vector (plain float): xyz by the estimate of 1/sqrt(z^2 + (y^2 + x^2)) */
static inline void egl_nt_norm(float v[4])
{
    const float L = v[2] * v[2] + (v[1] * v[1] + v[0] * v[0]);
    const float s = egl_rsqrt_est(L);
    v[0] *= s; v[1] *= s; v[2] *= s;
}
/* the output piece's I16N of x as the pass makes it (round to nearest), and the renderer's reading of it */
static inline float egl_nt_i16n_read(float x)
{
    const float e = x * 32767.5f - 0.5f;
    float t = e * 65536.0f;
    if (!(t > -2147483648.0f)) t = -2147483648.0f;   /* (NaN too: the shader's clamp gives the low end) */
    if (t > 2147483520.0f) t = 2147483520.0f;
    return (float)((int32_t)t >> 16) / 32767.0f;
}
/* ...its X11Y11Z10 field (k 0, 1: x, y; 2: z) and the renderer's reading of it */
static inline float egl_nt_cmp_read(float x, int k)
{
    const float e = k == 2 ? x * 0.9990234375f - 0.0009765625f : x * 0.99951171875f - 0.00048828125f;
    float t = e * 2147483648.0f;
    if (!(t > -2147483648.0f)) t = -2147483648.0f;
    if (t > 2147483520.0f) t = 2147483520.0f;
    return k == 2 ? (float)((int32_t)t >> 22) / 511.0f : (float)((int32_t)t >> 21) / 1023.0f;
}
/* one vertex: Nw the normal as the renderer read slot 4, T the tangent in id 27 (untransformed, exact); out S, slot 4
 * (o4) and slot 5's xyz (o5) as the pass writes them */
static inline void egl_nt_vertex(const egl_nt* t, const float Nw[4], const float T[3], float S[3], float o4[4], float o5[3])
{
    float Ni[4], Ti[4] = { T[0], T[1], T[2], 0.0f }, N[4], Tn[4];
    for (int k = 0; k < 4; k++) Ni[k] = egl_bin_mid(Nw[k]);
    egl_nt_xf(t, Ni, N);
    egl_nt_xf(t, Ti, Tn);
    if (t->norm & EGL_NT_NORM_N) egl_nt_norm(N);
    if (t->norm & EGL_NT_NORM_T) egl_nt_norm(Tn);
    egl_bin_s(N, Tn, S);
    for (int k = 0; k < 4; k++) o4[k] = egl_nt_i16n_read(N[k]);
    for (int k = 0; k < 3; k++) o5[k] = egl_nt_cmp_read(Tn[k], k);
}
/* the output piece's X11Y11Z10 field of x in the SPU's float mode (cflts(RZ(x s + b) 2^31): the product is exact in
 * double, the sum's RZ by hand) and the renderer's reading of it: what the vertex shader read before */
static inline float egl_nt_cmp_spu(float x, int k)
{
    const double e = k == 2 ? (double)x * 0.9990234375 - 0.0009765625 : (double)x * 0.99951171875 - 0.00048828125;
    float f = (float)e;
    if ((double)f != e && fabs((double)f) > fabs(e)) f = nextafterf(f, 0.0f);
    const double t = (double)f * 2147483648.0;
    const int32_t s = t >= 2147483648.0 ? INT32_MAX : t < -2147483648.0 ? INT32_MIN : (int32_t)t;
    return k == 2 ? (float)(s >> 22) / 511.0f : (float)(s >> 21) / 1023.0f;
}
#endif
