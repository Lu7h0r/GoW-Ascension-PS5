/* spu_region.h's forms of the float operations, conversions and shufb (spu_region.py --batch) against spu_helpers.h's scalar
 * references, on corner values and random words, in the SPU's float mode.
 *   bash rj_cc.sh <any module> test_region_ops.c <out>; <out> [millions of quadwords] */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "rj_replay.h"
#include "spu_region.h"
static long bad, n;
static void same(const char* w, __m128i r, u128 x, u128 a, u128 b, u128 c)
{ u128 y = spu_xu(r); for (int k = 0; k < 4; k++) if (y._u32[k] != x._u32[k] && bad++ < 20) printf("%s %08X %08X %08X: %08X, not %08X\n", w, a._u32[k], b._u32[k], c._u32[k], y._u32[k], x._u32[k]); }
static uint32_t val(void)
{
    static const uint32_t e[] = { 0, 1, 0x007FFFFF, 0x00800000, 0x3F800000, 0x7F000000, 0x7F7FFFFF, 0x7F800000, 0x7FB50000, 0x7FFFFFFF, 0x34000000, 0x5F800000 };
    const uint32_t x = rnd() << 16 ^ rnd(); switch (rnd() % 5) { case 0: return e[rnd() % 12] | (x & 0x80000000u); case 1: return x; case 2: return (x & 0x80FFFFFF) | (0x78 + rnd() % 16) << 23 % 32; default: return (x & 0x807FFFFF) | (0x60 + rnd() % 0x40) << 23; }
}
int main(int argc, char** argv)
{
    const long m = (argc > 1 ? atol(argv[1]) : 3) * 1000000; _mm_setcsr(0x1F80 | SPU_MXCSR_SPU_BITS); long runs = 0;
    for (long q = 0; q < m; q++) {
        u128 a, b, c, s, x[6]; for (int k = 0; k < 4; k++) a._u32[k] = val(), b._u32[k] = val(), c._u32[k] = val(), s._u32[k] = rnd() << 16 ^ rnd(); if (q & 3) for (int k = 0; k < 4; k++) s._u32[k] &= 0x1F1F1F1Fu;
        const __m128i A = spu_xv(a), B = spu_xv(b), C = spu_xv(c); const unsigned was = _mm_getcsr(); _mm_setcsr(0x1F80);
        x[0] = spu_fa_ref(a, b); x[1] = spu_fs_ref(a, b); x[2] = spu_fm_ref(a, b); x[3] = spu_fma_ref(a, b, c); x[4] = spu_fms_ref(a, b, c); x[5] = spu_fnms_ref(a, b, c);
        const u128 y0 = spu_cuflt_ref(s, 155), y1 = spu_cuflt_ref(s, 173), y2 = spu_cuflt_ref(s, 123), y3 = spu_csflt_ref(s, 155), y4 = spu_csflt_ref(s, 141), y5 = spu_csflt_ref(s, 250); _mm_setcsr(was);
        same("fa", rgn_o_fa(A, B), x[0], a, b, c); same("fs", rgn_o_fs(A, B), x[1], a, b, c); same("fm", rgn_o_fm(A, B), x[2], a, b, c);
        same("fma", rgn_o_fma(A, B, C), x[3], a, b, c); same("fms", rgn_o_fms(A, B, C), x[4], a, b, c); same("fnms", rgn_o_fnms(A, B, C), x[5], a, b, c);
        same("x fa", rgn_x_fa(A, B), x[0], a, b, c); same("x fs", rgn_x_fs(A, B), x[1], a, b, c); same("x fm", rgn_x_fm(A, B), x[2], a, b, c);
        same("x fma", rgn_x_fma(A, B, C), x[3], a, b, c); same("x fms", rgn_x_fms(A, B, C), x[4], a, b, c); same("x fnms", rgn_x_fnms(A, B, C), x[5], a, b, c);
        { __m128i far = _mm_setzero_si128(); const __m128i r0 = rgn_f_fm(&far, A, B), r1 = rgn_f_fma(&far, A, B, C), r2 = rgn_f_fnms(&far, A, B, C), r3 = rgn_f_fs(&far, A, B);     /* a run: right, or told */
          if (!RGN_FAR(far)) { runs++; same("run fm", r0, x[2], a, b, c); same("run fma", r1, x[3], a, b, c); same("run fnms", r2, x[5], a, b, c); same("run fs", r3, x[1], a, b, c); } }
        const __m128i S = spu_xv(s);
        same("cuflt", rgn_cuflt(S, 155), y0, s, s, s); same("cuflt 173", rgn_cuflt(S, 173), y1, s, s, s); same("cuflt 123", rgn_cuflt(S, 123), y2, s, s, s);
        same("csflt", rgn_csflt(S, 155), y3, s, s, s); same("csflt 141", rgn_csflt(S, 141), y4, s, s, s); same("csflt 250", rgn_csflt(S, 250), y5, s, s, s);
        same("shufb", rgn_shufb1(A, S), spu_shufb_ref(a, a, s), a, a, s); n++;
    }
    printf("%ld quadwords (%ld runs in range): %ld lanes differ\n", n, runs, bad); return bad != 0;
}
