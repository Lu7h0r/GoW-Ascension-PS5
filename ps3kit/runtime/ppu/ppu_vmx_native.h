/*
 * ps3recomp - AltiVec permutes, loads, stores and logic as host vector instructions (v00.95)
 *
 * The lifter writes these as C loops over the register's bytes; clang makes 166 instructions of a vperm and 105 of an
 * lvlx. tools/vmx_native_patch.py (the title's) puts these helpers in their place. A register holds the raw big-endian
 * guest bytes, byte 0 first, as in ppu_context. Without AVX2 (or with PPU_VMX_SCALAR) the loops are here as they were.
 */
#ifndef PPU_VMX_NATIVE_H
#define PPU_VMX_NATIVE_H
#include <stdint.h>
#include <string.h>
typedef __typeof__(((ppu_context*)0)->vr[0]) ppu_v128 __attribute__((aligned(16)));
#define PNV static inline __attribute__((always_inline))
#if defined(__AVX2__) && !defined(PPU_VMX_SCALAR)
#include <immintrin.h>
PNV __m128i pnv_l(const void* p) { return _mm_loadu_si128((const __m128i*)p); }
PNV void pnv_s(void* p, __m128i v) { _mm_storeu_si128((__m128i*)p, v); }
/* bytes 0-15, then 16 that a byte shuffle turns into zeros; and the same the other way round */
static const uint8_t pnv_left[32] __attribute__((aligned(32))) = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
    128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128 };
static const uint8_t pnv_right[32] __attribute__((aligned(32))) = { 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128,
    128, 128, 128, 128, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
PNV void ppu_nv_perm(void* d, const void* a, const void* b, const void* c)
{   /* a selector 0-15 takes A's byte, 16-31 B's: +0x70 (or -16) sets bit 7 of the ones that are the other's */
    const __m128i s = _mm_and_si128(pnv_l(c), _mm_set1_epi8(0x1F));
    const __m128i x = _mm_shuffle_epi8(pnv_l(a), _mm_add_epi8(s, _mm_set1_epi8(0x70)));
    const __m128i y = _mm_shuffle_epi8(pnv_l(b), _mm_sub_epi8(s, _mm_set1_epi8(16)));
    pnv_s(d, _mm_or_si128(x, y));
}
/* The guest's quadword accesses in one 16-byte move (the lifter's two 8-byte ones made a later 16-byte read of the
 * register wait for both). volatile: one access each, as the relaxed atomics were. */
PNV __m128i pnv_guest(uint64_t ea) { return *(const volatile __m128i*)(vm_base + ((uint32_t)ea & ~15u)); }
PNV void ppu_nv_lvx(void* d, uint64_t ea) { pnv_s(d, pnv_guest(ea)); }
PNV void ppu_nv_stvx(uint64_t ea, const void* s)
{
    const uint32_t e = (uint32_t)ea & ~15u;
    if (vm_raw_st_ok(e, 16)) *(volatile __m128i*)(vm_base + e) = pnv_l(s);
    else vm_st_raw_slow(e, s, 16);
}
PNV void ppu_nv_lvlx(void* d, uint64_t ea)
{ pnv_s(d, _mm_shuffle_epi8(pnv_guest(ea), pnv_l(pnv_left + ((uint32_t)ea & 15u)))); }
PNV void ppu_nv_lvrx(void* d, uint64_t ea)
{ pnv_s(d, _mm_shuffle_epi8(pnv_guest(ea), pnv_l(pnv_right + ((uint32_t)ea & 15u)))); }
PNV void ppu_nv_iota(void* d, uint32_t b) { pnv_s(d, _mm_add_epi8(_mm_set1_epi8((char)b), pnv_l(pnv_left))); }
#define ppu_nv_spltw(d, b, k) pnv_s((d), _mm_shuffle_epi32(pnv_l(b), (k) * 0x55))
#define ppu_nv_sldoi(d, a, b, n) pnv_s((d), _mm_alignr_epi8(pnv_l(b), pnv_l(a), (n)))
#define ppu_nv_spltisw(d, v) pnv_s((d), _mm_set1_epi32((int)__builtin_bswap32((uint32_t)(int32_t)(v))))
#define ppu_nv_spltish(d, v) pnv_s((d), _mm_set1_epi16((short)__builtin_bswap16((uint16_t)(int16_t)(v))))
PNV void ppu_nv_and(void* d, const void* a, const void* b) { pnv_s(d, _mm_and_si128(pnv_l(a), pnv_l(b))); }
PNV void ppu_nv_or(void* d, const void* a, const void* b) { pnv_s(d, _mm_or_si128(pnv_l(a), pnv_l(b))); }
PNV void ppu_nv_xor(void* d, const void* a, const void* b) { pnv_s(d, _mm_xor_si128(pnv_l(a), pnv_l(b))); }
PNV void ppu_nv_andc(void* d, const void* a, const void* b) { pnv_s(d, _mm_andnot_si128(pnv_l(b), pnv_l(a))); }
PNV void ppu_nv_sel(void* d, const void* a, const void* b, const void* c)
{ const __m128i m = pnv_l(c); pnv_s(d, _mm_or_si128(_mm_andnot_si128(m, pnv_l(a)), _mm_and_si128(m, pnv_l(b)))); }
PNV void ppu_nv_mrghw(void* d, const void* a, const void* b) { pnv_s(d, _mm_unpacklo_epi32(pnv_l(a), pnv_l(b))); }
PNV void ppu_nv_mrglw(void* d, const void* a, const void* b) { pnv_s(d, _mm_unpackhi_epi32(pnv_l(a), pnv_l(b))); }
#else
#error "ppu_vmx_native.h: build the lifted PPU code with AVX2 (ASCENSION_PPU_AVX2), or leave tools/vmx_native_patch.py out"
#endif
#endif
