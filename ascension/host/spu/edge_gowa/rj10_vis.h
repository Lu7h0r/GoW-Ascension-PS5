/* RenJob10 (jobmod_bf8bf67dc387_e6978): the culling of an object's parts, whole functions at a time.
 *
 * The job takes a list of objects. For each it loads the object, its joints, its parts and the views' occluders in
 * steps (0x8820 runs the two loaders' state machines, 0x7BA8 and 0x6F40, one DMA step a call, between the parts), and
 * 0x89E0 goes over a batch of up to 16 parts: is the part switched on, how far is it, what box do its joints put it in
 * (0x75F0), in which views is that box inside the six planes (and not behind an occluder, 0x4040 / 0x41B0). The parts
 * left go out in one list DMA and one draw record (0x5B00).
 *
 * The SPU code did this through ~60 calls an object of small helpers, each DMA and each tag wait with the interrupts
 * switched off and on by two indirect branches. Here:
 *   rj10_pump_8820   0x8820 with the loaders and their DMA helpers: the same MFC commands and tag waits in the same
 *                    order with the same interrupt enable, straight to the channels (a wait right after the same
 *                    wait, with nothing started between them, is made once: r10_tag_wait).
 *   rj10_parts_89e0  0x89E0 whole, with 0x6160, 0x75F0 (two joints at a time in AVX2), the plane test (eight planes
 *                    at a time), 0x4040, 0x41B0 and the pump above. 0x5B00 (the record's writer) stays lifted.
 *   rj10_next_6160   0x6160 where others call it.
 *
 * What they leave: the local store but for the stack below the caller's frame, r0, r1, r3, r80-r127 as the lifted
 * code. Dead and not reproduced: r2, r4-r79 (volatile in the SPU's calling convention; none of the callers' code after
 * the calls reads one before writing it) and the stack the callees used (tests/test_rj10_vis.c fills both with noise
 * after the native and runs the rest of the object: the same DMA and local store). One thing of that stack does reach
 * the output, as in the game's own code: 0x89E0 builds the draw record's 144-byte description on its stack and never
 * writes 2 bytes at 0x18, the part list past its count, 2 bytes at 0x42, the low four bits at 0x86, the byte at 0x87 and
 * 6 at 0x8A, so these hold what the stack held (in the saved states old part numbers and digits, other ones from record
 * to record); after a native they can hold other leftovers.
 * Floats: plain AVX ops in the SPU mode are the lifted helpers' fast path while every operand is small enough that no
 * result nears 2^127 (the operands are tested against 2^40 or 2^60); a zero's sign is made + where a value is kept.
 * Anything else (slots or places not as in the game, a DMA that is not 16-byte aligned, big numbers) goes to the lifted
 * function that does it, and the whole native declines on what it cannot hand over (tested before anything is written).
 * Off: GOWA_EDGE_OFF=R10, or live with the lab's "edge disable R10/89E0". Test: tests/run_rj10.sh. */
#ifndef GOWA_RJ10_VIS_H
#define GOWA_RJ10_VIS_H
#include <stdint.h>
#include <string.h>

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_ASSUME_SPU_FP) && SPU_H2
#include <immintrin.h>
#ifndef R10_DONE   /* the test spoils here what the natives leave as dead */
#define R10_DONE(c, sp, has_r3) ((void)0)
#endif
#ifndef R10_COUNT  /* and counts which ways the calls take */
#define R10_COUNT(k) ((void)0)
#endif
#define R10_F static inline __attribute__((always_inline))
#define R10_N static __attribute__((noinline))
#define R10_LS (SPU_LS_SIZE - 1u)
#define R10_FN_(a) jobmod_bf8bf67dc387_e6978_spu_func_0000##a
/* a call of a lifted function, as lifted code makes it (the title's SPU_CALL_END names ctx itself) */
#define R10_LIFTED(c, a, sp, ret) do { spu_context* const ctx = (c); _mm_store_si128((__m128i*)&ctx->gpr[1], (sp)); \
        ctx->gpr[0] = spu_link(ret); const int32_t si_ = (int32_t)ctx->image_id; ctx->host_depth++; R10_FN_(a)(ctx); \
        SPU_CALL_END(ctx, (ret), si_); } while (0)

R10_F uint32_t r10_w(const uint8_t* ls, uint32_t a) { uint32_t v; memcpy(&v, ls + (a & (R10_LS & ~3u)), 4); return __builtin_bswap32(v); }
R10_F uint32_t r10_h(const uint8_t* ls, uint32_t a) { uint16_t v; memcpy(&v, ls + (a & (R10_LS & ~1u)), 2); return __builtin_bswap16(v); }
R10_F uint32_t r10_b(const uint8_t* ls, uint32_t a) { return ls[a & R10_LS]; }
R10_F void r10_sw(uint8_t* ls, uint32_t a, uint32_t v) { v = __builtin_bswap32(v); memcpy(ls + (a & (R10_LS & ~3u)), &v, 4); }
R10_F void r10_sh(uint8_t* ls, uint32_t a, uint32_t v) { const uint16_t h = __builtin_bswap16((uint16_t)v); memcpy(ls + (a & (R10_LS & ~1u)), &h, 2); }
#define R10_SW _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)
R10_F __m128i r10_q(const uint8_t* ls, uint32_t a) { return _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + (a & (R10_LS & ~15u)))), R10_SW); }
R10_F void r10_sq(uint8_t* ls, uint32_t a, __m128i v) { _mm_storeu_si128((__m128i*)(ls + (a & (R10_LS & ~15u))), _mm_shuffle_epi8(v, R10_SW)); }
/* two quadwords, a in the low half (both addresses inside the local store and aligned) */
R10_F __m256i r10_q2(const uint8_t* ls, uint32_t a, uint32_t b)
{
    return _mm256_shuffle_epi8(_mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)(ls + a))),
                                                       _mm_loadu_si128((const __m128i*)(ls + b)), 1), _mm256_broadcastsi128_si256(R10_SW));
}
R10_F u128 r10_u(__m128i v) { u128 r; memcpy(&r, &v, 16); return r; }
R10_F __m128i r10_v(u128 v) { __m128i r; memcpy(&r, &v, 16); return r; }
R10_F void r10_reg(spu_context* c, int n, uint32_t v) { _mm_store_si128((__m128i*)&c->gpr[n], _mm_set1_epi32((int)v)); }
R10_F void r10_regv(spu_context* c, int n, __m128i v) { _mm_store_si128((__m128i*)&c->gpr[n], v); }
R10_F uint32_t r10_w0(__m128i v) { return (uint32_t)_mm_cvtsi128_si32(v); }

/* the job's memory: J the job's area, I = J + 21680 + slot * 36560 an object, M = J + 0x17250 + slot * 10480 a batch
 * of parts (count, indices, 16 records of 80 and 16 of 48 bytes, 512 joint boxes, 16 pointers to them, a DMA list) */
#define R10_INST(J, s) ((J) + 21680u + (s) * 36560u)
#define R10_BATCH(J, s) ((J) + 0x17250u + (s) * 10480u)
#define R10_JOB_END 0x1F000u   /* past the last thing at J (the object's address at +0x1E680) */

/* ---- DMA and tags, as 0x6690 / 0x6380 / 0x6508 / 0x6310 do them ---- */
R10_F void r10_tag(spu_context* c, uint32_t tag)
{
    spu_wrch_k(c, MFC_WrTagMask, spu_make_preferred_u32(1u << tag));
    spu_wrch(c, MFC_WrTagUpdate, spu_make_preferred_u32(2));
}
/* A wait for a tag right after another for the same tag, with no command in between, finds what the first one found and
 * leaves the same channel state: idle is the tag of the last wait while nothing was started since (~0: not known), and
 * such a wait is left out (the parts loop polls the loaders before every part). Not while the program takes tag
 * events: each wait raises one. */
R10_F void r10_tag_wait(spu_context* c, uint32_t* idle, uint32_t tag)
{
    if (*idle == tag && !(c->event_mask & 1u)) return;
    *idle = tag;
    const uint32_t ie = c->int_enable & 1u;
    if (ie) c->int_enable = 0;
    r10_tag(c, tag);
    if (ie) c->int_enable = 1;
}
/* a GET of any size with the wait for its tag; sp: the frame a lifted 0x6690 may use below */
R10_N void r10_get(spu_context* c, uint32_t* idle, __m128i sp, uint32_t ea, uint32_t lsa, uint32_t size, uint32_t tag)
{
    if (!size) return;
    *idle = tag;
    if (__builtin_expect(((ea | lsa) & 15u) || (size <= 15u && !(size & (size - 1u))), 0)) {
        R10_COUNT(get_lifted);
        r10_reg(c, 3, ea); r10_reg(c, 4, lsa); r10_reg(c, 5, size); r10_reg(c, 6, tag); r10_reg(c, 7, 1); r10_reg(c, 8, 0);
        R10_LIFTED(c, 6690, sp, 0x7D04u);
        *idle = ~0u;
        return;
    }
    const uint32_t ie = c->int_enable & 1u;
    if (ie) c->int_enable = 0;
    uint64_t e = ea;
    do {
        const uint32_t n = size > 16383u ? 16384u : size > 15u ? size & ~15u : size > 7u ? 8u : size > 3u ? 4u : size > 1u ? 2u : 1u;
        spu_wrch_k(c, MFC_LSA, spu_make_preferred_u32(lsa));
        spu_wrch_k(c, MFC_EAH, spu_make_preferred_u32((uint32_t)(e >> 32)));
        spu_wrch_k(c, MFC_EAL, spu_make_preferred_u32((uint32_t)e));
        spu_wrch_k(c, MFC_Size, spu_make_preferred_u32(n));
        spu_wrch_k(c, MFC_TagID, spu_make_preferred_u32(tag));
        spu_wrch(c, MFC_Cmd, spu_make_preferred_u32(64));
        lsa += n; e += n; size -= n;
    } while (size);
    r10_tag(c, tag);
    if (ie) c->int_enable = 1;
}
/* a list command and the wait for its tag: 68 GETL, 37 PUTLB; n elements at list */
R10_N void r10_list(spu_context* c, uint32_t* idle, uint32_t list, uint32_t lsa, uint32_t n, uint32_t tag, uint32_t cmd)
{
    if (!n) return;
    *idle = tag;
    const uint32_t ie = c->int_enable & 1u;
    if (ie) c->int_enable = 0;
    spu_wrch_k(c, MFC_LSA, spu_make_preferred_u32(lsa));
    spu_wrch_k(c, MFC_EAH, spu_make_preferred_u32(0));
    spu_wrch_k(c, MFC_EAL, spu_make_preferred_u32(list));
    spu_wrch_k(c, MFC_Size, spu_make_preferred_u32(n * 8u));
    spu_wrch_k(c, MFC_TagID, spu_make_preferred_u32(tag));
    spu_wrch(c, MFC_Cmd, spu_make_preferred_u32(cmd));
    r10_tag(c, tag);
    if (ie) c->int_enable = 1;
}

/* ---- the loaders (0x7BA8: the object; 0x6F40: a batch of parts). sp: 0x8820's frame ---- */
R10_N uint32_t r10_load_lifted(spu_context* c, __m128i sp, uint32_t J, uint32_t s, uint32_t tag)
{
    R10_COUNT(load_lifted);
    r10_reg(c, 3, s); r10_reg(c, 4, J); r10_reg(c, 5, tag); r10_reg(c, 6, 1);
    R10_LIFTED(c, 7B88, sp, 0x8948u);
    return c->gpr[3]._u32[0];
}
R10_N uint32_t r10_load(spu_context* c, uint32_t* idle, __m128i sp, uint32_t J, uint32_t s, uint32_t tag)
{
    uint8_t* const ls = c->ls;
    if (s > 3u) { r10_tag_wait(c, idle, tag); return ~0u; }
    const uint32_t slot = r10_b(ls, J + 21436u), nv = r10_b(ls, J + 20259u);
    if (slot > 1u || (s >= 2u && nv > 4u)) { *idle = ~0u; return r10_load_lifted(c, sp, J, s, tag); }
    r10_tag_wait(c, idle, tag);
    if (s == 0) R10_COUNT(load0); else if (s == 1) R10_COUNT(load1); else if (s == 2) R10_COUNT(load2); else R10_COUNT(load3);
    const uint32_t I = R10_INST(J, slot), views = r10_b(ls, J + 21438u);
    const __m128i sp7 = _mm_add_epi32(sp, _mm_set1_epi32(-256));
    if (s == 0) { r10_get(c, idle, sp7, r10_w(ls, J + 0x1E680u), I + 16u, 96u, tag); return 1; }
    if (s == 1) {   /* the joints' matrices, the masks */
        const uint32_t k = r10_h(ls, I + 0x40u) * r10_h(ls, I + 0x42u), b = (k + 15u) & ~15u;
        r10_get(c, idle, sp7, r10_w(ls, I + 0x2Cu), I + 176u, 96u, tag);
        r10_get(c, idle, sp7, r10_w(ls, I + 0x44u), I + 1312u, k << 6, tag);
        r10_get(c, idle, sp7, r10_w(ls, I + 0x30u) + 304u, I + 112u, 32u, tag);
        r10_get(c, idle, sp7, r10_w(ls, I + 0x48u), I + 30240u, b, tag);
        r10_get(c, idle, sp7, r10_w(ls, I + 0x10u), I + 272u, 16u, tag);
        const uint32_t e = r10_w(ls, I + 0x4Cu);
        if (e) r10_get(c, idle, sp7, e, I + 30304u, b, tag);
        else for (uint32_t i = 0; i < b; i += 16u) r10_sq(ls, I + 30304u + i, _mm_setzero_si128());
        if (r10_b(ls, J + 21438u)) {
            r10_get(c, idle, sp7, r10_w(ls, I + 0x54u), J + 21440u, 240u, tag);
            r10_get(c, idle, sp7, r10_w(ls, I + 0x50u), J + 18448u, 1824u, tag);
        }
        return 2;
    }
    const uint32_t bytes = (r10_h(ls, I + 0xB4u) + 7u) >> 3;   /* of a mask with a bit a part */
    if (s == 2) {   /* the box packing's scale, the parts' masks, the occluders */
        const __m128i half = _mm_set1_epi32(0x3F000000), one = _mm_set1_epi32(0x3F800000), sign = _mm_set1_epi32((int)0x80000000u);
        const u128 r73 = r10_u(r10_q(ls, I + 0x110u)), r88 = r10_u(r10_q(ls, I + 0x70u)), r85 = r10_u(r10_q(ls, I + 0x80u));
        const u128 r74 = r10_u(_mm_shuffle_epi32(r10_v(r73), 0xFF));
        const u128 r65 = spu_fm(r74, r10_u(_mm_set1_epi32(0x40000000)));
        const u128 r64 = spu_fi(r65, spu_frest(r65));
        const u128 r61 = spu_fma(spu_fnms(r64, r65, r10_u(one)), r64, r64);
        r10_sq(ls, I + 0x80u, r10_v(r88));
        r10_sq(ls, I + 0x70u, r10_v(spu_fm(spu_fs(r85, r88), r10_u(half))));
        r10_sq(ls, I + 0x90u, r10_v(r61));
        r10_sq(ls, I + 0xA0u, r10_v(spu_fm(spu_fs(r73, r74), r10_u(_mm_xor_si128(r10_v(r61), sign)))));
        memset(ls + I + 30416u, 0xFF, bytes);
        for (uint32_t k = 0; k < 4; k++) {
            const uint32_t v = r10_b(ls, I + 105u + k), to = I + 32464u + 1024u * k;
            if (v) r10_get(c, idle, sp7, r10_w(ls, I + 216u + 4u * v), to, (bytes + 15u) & 32752u, tag);
            else memset(ls + to, 0, bytes);
        }
        r10_get(c, idle, sp7, r10_w(ls, I + 0xD4u), I + 288u, r10_h(ls, I + 0xB6u) << 4, tag);
        if (!r10_b(ls, J + 21438u)) return 3;
        uint32_t cnt[4] = {0, 0, 0, 0};
        for (uint32_t v = 0; v < nv; v++) {
            const uint32_t V = J + 18720u + 384u * v, n = r10_h(ls, V + 0x170u);
            cnt[v] = n;
            if (n) { const uint32_t z = (n * 52u + 15u) & ~15u; r10_get(c, idle, sp7, r10_w(ls, V + 0x16Cu), J + 4608u * (v + 1u) - z, z, tag); }
        }
        r10_sh(ls, I + 2u, nv);
        for (uint32_t v = 0; v < nv; v++) r10_sw(ls, 0xEC80u + 4u * v, cnt[v]);   /* 0x4980 */
        return 3;
    }
    /* 3: the occluders' planes; the parts left by the masks of the object's four lists */
    r10_sh(ls, I, 0);
    memset(ls + I + 31440u, 0, bytes);
    if (views) for (uint32_t v = 0; v < nv; v++) {
        const uint32_t V = J + 18720u + 384u * v, n = r10_h(ls, V + 0x170u), src = J + 4608u * (v + 1u) - ((n * 52u + 15u) & 0xFFF0u);
        const int five = ls[I + 0x68u] & 32;
        for (uint32_t i = 0; i < n; i++) {
            r10_reg(c, 4, src + 52u * i);
            r10_regv(c, 5, r10_q(ls, V + 0xE0u)); r10_regv(c, 6, r10_q(ls, V + 0xF0u));
            if (five) { r10_reg(c, 3, J + 4608u * v + 96u * i); R10_LIFTED(c, 43C8, sp7, 0x81C8u); }
            else { r10_reg(c, 3, J + 3840u * v + 80u * i); R10_LIFTED(c, 46A0, sp7, 0x84F8u); }
        }
    }
    {
        const uint32_t x = r10_b(ls, J + 20261u), op = x == 0xFFu ? 0xFFu : r10_b(ls, J + 18639u + 8u * x);
        uint8_t *const m = ls + I + 32464u, *const out = ls + I + 31440u, *const vis = ls + I + 30416u;
        const uint8_t *p[4] = {m, m + 1024, m + 2048, m + 3072}, *base = out;
        if (op == 0) { base = p[0]; p[0] = p[1]; }
        else if (op < 4) { base = p[op]; p[op] = p[0]; }
        uint32_t j = 0;
        if (bytes <= 1024u) for (; j < bytes; j += 32) {
            /* the last block's bytes past the mask stay as they are */
            const uint32_t left = bytes - j;
            const __m256i keep = left >= 32 ? _mm256_setzero_si256()
                                            : _mm256_cmpgt_epi8(_mm256_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
                                                                                 22, 23, 24, 25, 26, 27, 28, 29, 30, 31), _mm256_set1_epi8((char)(left - 1)));
#define R10_Y(q) _mm256_loadu_si256((const __m256i*)((q) + j))
            const __m256i o = _mm256_or_si256(_mm256_or_si256(R10_Y(p[0]), R10_Y(p[1])), _mm256_or_si256(R10_Y(p[2]), R10_Y(p[3])));
            const __m256i b = R10_Y(base), was = R10_Y(out), v = R10_Y(vis);
            _mm256_storeu_si256((__m256i*)(out + j), _mm256_blendv_epi8(_mm256_andnot_si256(o, b), was, keep));
            _mm256_storeu_si256((__m256i*)(vis + j), _mm256_and_si256(v, _mm256_or_si256(keep, _mm256_or_si256(o, b))));
#undef R10_Y
        }
        else for (; j < bytes; j++) {
            const uint8_t o = p[0][j] | p[1][j] | p[2][j] | p[3][j], b = base[j];
            out[j] = b & (uint8_t)~o; vis[j] &= o | b;
        }
    }
    return 4;
}
R10_N uint32_t r10_parts_lifted(spu_context* c, __m128i sp, uint32_t J, uint32_t s, uint32_t slot, uint32_t tag)
{
    R10_COUNT(parts_lifted);
    r10_reg(c, 3, s); r10_reg(c, 4, J); r10_reg(c, 5, slot); r10_reg(c, 6, tag); r10_reg(c, 7, 1);
    R10_LIFTED(c, 6F40, sp, 0x88E0u);
    return c->gpr[3]._u32[0];
}
R10_F void r10_grow(uint8_t* ls, uint32_t at, uint32_t by)   /* a list element's size, bits 0-14 */
{ const uint32_t w = r10_w(ls, at); r10_sw(ls, at, (w & ~0x7FFFu) | (((w & 0x7FFFu) + by) & 0x7FFFu)); }
R10_N uint32_t r10_parts(spu_context* c, uint32_t* idle, __m128i sp, uint32_t J, uint32_t s, uint32_t slot, uint32_t tag)
{
    uint8_t* const ls = c->ls;
    if (s > 1u) { r10_tag_wait(c, idle, tag); return ~0u; }
    const uint32_t ms = r10_b(ls, J + 21437u);
    if (ms > 1u || slot > 1u || r10_h(ls, R10_BATCH(J, ms)) > 16u) { *idle = ~0u; return r10_parts_lifted(c, sp, J, s, slot, tag); }
    r10_tag_wait(c, idle, tag);
    const uint32_t M = R10_BATCH(J, ms), n = r10_h(ls, M), la = J + 0x1C430u, lb = J + 0x1C4B0u;
    if (s == 0) R10_COUNT(parts0); else R10_COUNT(parts1);
    if (s == 0) {   /* the parts' two records: neighbours in one list element */
        if (!n) return ~0u;
        const uint32_t I = R10_INST(J, slot), ea = r10_w(ls, I + 0xD0u), eb = r10_w(ls, I + 0x1Cu);
        uint32_t was = r10_h(ls, M + 2u), k = 1;
        r10_sw(ls, la, 80u); r10_sw(ls, la + 4u, ea + was * 80u);
        r10_sw(ls, lb, 48u); r10_sw(ls, lb + 4u, eb + was * 48u);
        for (uint32_t i = 1; i < n; i++) {
            const uint32_t x = r10_h(ls, M + 2u + 2u * i);
            if (was == x - 1u) { r10_grow(ls, la + 8u * k - 8u, 80u); r10_grow(ls, lb + 8u * k - 8u, 48u); }
            else {
                r10_sw(ls, la + 8u * k, 80u); r10_sw(ls, la + 8u * k + 4u, ea + x * 80u);
                r10_sw(ls, lb + 8u * k, 48u); r10_sw(ls, lb + 8u * k + 4u, eb + x * 48u);
                k++;
            }
            was = x;
        }
        r10_list(c, idle, la, M + 48u, k, tag, 68u);
        r10_list(c, idle, lb, M + 1328u, k, tag, 68u);
        return 1;
    }
    /* 1: the joint boxes of the parts whose box the game has not made yet (a part of one joint has it in its record) */
    uint32_t at = la, to = M + 2096u, next = 0;
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t A = M + 48u + 80u * k, joints = r10_h(ls, A + 0x28u);
        if (r10_w(ls, M + 1328u + 48u * k + 12u) & 0x7F800000u) continue;
        r10_sw(ls, M + 10288u + 4u * k, A);
        if (joints <= 1u) continue;
        r10_sw(ls, M + 10288u + 4u * k, to);
        const uint32_t ea = r10_w(ls, A), size = joints << 4;
        if (ea == next && (r10_w(ls, at - 8u) & 0x7FFFu) + size <= 16384u) r10_grow(ls, at - 8u, size);
        else { r10_sw(ls, at, size & 0x7FFFu); r10_sw(ls, at + 4u, ea); at += 8u; next = ea + size; }
        to += size;
    }
    r10_list(c, idle, la, M + 2096u, (at - la) >> 3, tag, 68u);
    return 2;
}
/* 0x8820. sp: its caller's frame. Returns whether a loader did anything */
R10_F int r10_pump(spu_context* c, uint32_t* idle, __m128i sp, uint32_t J, int parts, int object, uint32_t slot, int parts_all, int object_all)
{
    uint8_t* const ls = c->ls;
    const uint32_t tag = r10_b(ls, J + 21424u);
    const __m128i sp8 = _mm_add_epi32(sp, _mm_set1_epi32(-144));
    int did = 0;
    if (object) for (;;) {
        const uint32_t s = r10_w(ls, J + 21428u);
        if (s > 3u) { r10_tag_wait(c, idle, tag); r10_sw(ls, J + 21428u, ~0u); break; }
        did = 1;
        r10_sw(ls, J + 21428u, r10_load(c, idle, sp8, J, s, tag));
        if (!object_all) break;
    }
    if (parts) for (;;) {
        const uint32_t s = r10_w(ls, J + 21432u);
        if (s > 1u) { r10_tag_wait(c, idle, tag); r10_sw(ls, J + 21432u, ~0u); break; }
        did = 1;
        const uint32_t t = r10_parts(c, idle, sp8, J, s, slot, tag);
        r10_sw(ls, J + 21432u, t);
        if (!parts_all || t == ~0u) break;
    }
    return did;
}
/* what the natives need to be so before they start: J and the stack in their places, tags that exist, no journal */
R10_F int r10_ready(const spu_context* c, uint32_t J, uint32_t sp, uint32_t below)
{
    if (SPU_X_IRQ(c) || g_spu_iojrn_ever) return 0;
    if ((J | sp) & 15u) return 0;
    if (J > SPU_LS_SIZE - R10_JOB_END || J < 0xEC90u || sp < J + R10_JOB_END + below || sp > SPU_LS_SIZE - 32u) return 0;
    return r10_b(c->ls, J + 21424u) <= 31u;
}
static int rj10_pump_8820(spu_context* c)
{
    const u128* const g = c->gpr;
    const uint32_t J = g[3]._u32[0], sp = g[1]._u32[0];
    if (!r10_ready(c, J, sp, 0x1000u)) return 0;
    const __m128i r1 = _mm_load_si128((const __m128i*)&g[1]), r0 = _mm_load_si128((const __m128i*)&g[0]);
    r10_sq(c->ls, sp + 16u, r0);
    uint32_t idle = ~0u;
    r10_pump(c, &idle, r1, J, g[4]._u8[0] != 0, g[5]._u8[0] != 0, g[6]._u32[0], g[7]._u8[0] != 0, g[8]._u8[0] != 0);
    r10_regv(c, 0, r0); r10_regv(c, 1, r1);
    R10_DONE(c, sp, 0);
    return 1;
}

/* ---- 0x6160: the next parts of the object whose bits are set, into the batch being loaded ---- */
R10_F void r10_next(uint8_t* ls, uint32_t J, uint32_t slot)
{
    const uint32_t I = R10_INST(J, slot), M = R10_BATCH(J, r10_b(ls, J + 21437u));
    const uint32_t total = r10_h(ls, I + 0xB4u), most = r10_h(ls, I + 0xBEu);
    uint32_t at = r10_h(ls, I), n = 0;
    if (total > at && most) {
        for (;;) {
            /* the bits from at on, up to 57 of them */
            uint64_t w; memcpy(&w, ls + I + 30416u + (at >> 3), 8);
            w >>= at & 7u;
            const uint32_t have = 64u - (at & 7u);
            uint32_t base = at;
            while (w) {
                const uint32_t x = base + (uint32_t)__builtin_ctzll(w);
                if (x >= total) break;
                r10_sh(ls, M + 2u + 2u * n, x);
                w &= w - 1u;
                if (++n == most) { at = x + 1u; goto out; }
            }
            at = base + have;
            if (at >= total) { at = total; break; }
        }
    }
out:
    r10_sh(ls, M, n);
    r10_sh(ls, I, at);
}
static int rj10_next_6160(spu_context* c)
{
    const uint32_t J = c->gpr[3]._u32[0], slot = c->gpr[4]._u8[0];
    if ((J & 15u) || J > SPU_LS_SIZE - R10_JOB_END || slot > 1u || r10_b(c->ls, J + 21437u) > 1u) return 0;
    if (r10_h(c->ls, R10_INST(J, slot) + 0xBEu) > 16u || r10_h(c->ls, R10_INST(J, slot) + 0xB4u) > 8192u) return 0;
    r10_next(c->ls, J, slot);
    R10_DONE(c, c->gpr[1]._u32[0], 0);
    return 1;
}

/* ---- 0x75F0: the box of a part from its joints' boxes or spheres ---- */
/* sqrt(x) the way the SPU code gets it (frsqest, fi, one Newton step, times x) for x in 2^-126 .. 2^126; 0 at 2^-126 and below */
R10_F __m128 r10_sqrt(__m128 x)
{
    const uint32_t u = r10_w0(_mm_castps_si128(x));
    if ((int32_t)u <= 0x00800000) return _mm_setzero_ps();
    const uint32_t est = spu_frsqest_fraction_lut[u >> 18 & 0x3Fu], ex = 190u - ((u >> 23) + 1u) / 2u;
    const uint64_t m = ((uint64_t)(0x2000u | (est >> 10 & 0x1FFFu)) << 19) - (uint64_t)(est & 0x3FFu) * (u & 0x7FFFFu);
    const int low = m < ((uint64_t)1 << 32);
    const uint32_t f = (ex - (uint32_t)low) << 23 | ((uint32_t)((low ? m << 1 : m) >> 9) & 0x7FFFFFu);
    const __m128 y = _mm_castsi128_ps(_mm_cvtsi32_si128((int)f)), half = _mm_set_ss(0.5f), one = _mm_set_ss(1.0f);
    const __m128 k = _mm_fnmadd_ss(x, _mm_mul_ss(y, y), one);
    return _mm_mul_ss(_mm_fmadd_ss(k, _mm_mul_ss(y, half), y), x);
}
#define R10_BIG40 ((int)0xA7000000u)   /* 2^40's word, doubled */
#define R10_BIG60 ((int)0xBB000000u)   /* 2^60's */
R10_F int r10_any_big(__m128i twice, int lim) { return !_mm_testz_si128(_mm_cmpeq_epi32(_mm_max_epu32(twice, _mm_set1_epi32(lim)), twice), _mm_set1_epi32(-1)); }
typedef struct r10_box { __m128 mid, ext; uint32_t on, mirror; } r10_box;
/* A the part's record, P its joints' records (A itself for a part of one), vis the joints' bits, mats their matrices */
R10_N int r10_bounds(const uint8_t* ls, uint32_t A, uint32_t P, uint32_t vis, uint32_t mats, __m128i scale, __m128i bias, uint32_t base, r10_box* o)
{
    const uint32_t joints = r10_h(ls, A + 0x28u), n = joints > 1u ? joints : 1u;
    if ((P & 15u) || n > 4096u || P > SPU_LS_SIZE - 16u * n) return 0;
    const int spheres = !(ls[A + 0x1Du] & 4);
    const __m256 S = _mm256_castsi256_ps(_mm256_broadcastsi128_si256(scale)), B = _mm256_castsi256_ps(_mm256_broadcastsi128_si256(bias));
    const __m256 mag = _mm256_castsi256_ps(_mm256_set1_epi32(0x7FFFFFFF));
    const __m256 k15 = _mm256_set1_ps(0x1p-15f), k31 = _mm256_set1_ps(0x1p-31f);
    const __m256i lo16 = _mm256_set1_epi32(0xFFFF), xyz = _mm256_setr_epi32(-1, -1, -1, 0, -1, -1, -1, 0);
    __m256i big = _mm256_and_si256(_mm256_broadcastsi128_si256(_mm_max_epu32(_mm_add_epi32(scale, scale), _mm_add_epi32(bias, bias))), xyz);
    __m256 top = _mm256_castsi256_ps(_mm256_setr_epi32((int)0xFF7FFFFFu, (int)0xFF7FFFFFu, (int)0xFF7FFFFFu, 0, (int)0xFF7FFFFFu, (int)0xFF7FFFFFu, (int)0xFF7FFFFFu, 0));
    __m256 bot = _mm256_castsi256_ps(_mm256_setr_epi32(0x7F7FFFFF, 0x7F7FFFFF, 0x7F7FFFFF, 0, 0x7F7FFFFF, 0x7F7FFFFF, 0x7F7FFFFF, 0));
    __m256 R, X, M0, M1, M2;
    uint32_t bits = 0, i = 0;
    do {
        const uint32_t ra = P + 16u * i, rb = i + 1u < n ? ra + 16u : ra;
        const uint32_t ia = base + (ls[ra + 12u] | (uint32_t)(ls[ra + 14u] >> 6) << 8), ib = base + (ls[rb + 12u] | (uint32_t)(ls[rb + 14u] >> 6) << 8);
        const uint32_t pa = (mats + (ia << 6)) & (R10_LS & ~15u), pb = (mats + (ib << 6)) & (R10_LS & ~15u);
        if (pa > SPU_LS_SIZE - 64u || pb > SPU_LS_SIZE - 64u) return 0;
        bits |= (uint32_t)ls[(vis + (ia >> 3)) & R10_LS] >> (ia & 7u) | (uint32_t)ls[(vis + (ib >> 3)) & R10_LS] >> (ib & 7u);
        const __m256i m0 = r10_q2(ls, pa, pb), m1 = r10_q2(ls, pa + 16u, pb + 16u), m2 = r10_q2(ls, pa + 32u, pb + 32u), m3 = r10_q2(ls, pa + 48u, pb + 48u);
        const __m256i W = r10_q2(ls, ra, rb);
        big = _mm256_max_epu32(big, _mm256_max_epu32(_mm256_max_epu32(_mm256_add_epi32(m0, m0), _mm256_add_epi32(m1, m1)),
                                                     _mm256_max_epu32(_mm256_add_epi32(m2, m2), _mm256_add_epi32(m3, m3))));
        M0 = _mm256_castsi256_ps(m0); M1 = _mm256_castsi256_ps(m1); M2 = _mm256_castsi256_ps(m2);
        __m256 C;
        if (spheres) {
            C = _mm256_castsi256_ps(W);
            __m256i r = _mm256_or_si256(_mm256_and_si256(_mm256_slli_epi32(W, 7), _mm256_set1_epi32(0x7F800000)),
                                        _mm256_and_si256(_mm256_slli_epi32(W, 9), _mm256_set1_epi32(0x7FFE00)));   /* the packed radius */
            r = _mm256_shuffle_epi32(r, 0xFF);
            const __m256i ww = _mm256_blendv_epi8(r, W, xyz);
            big = _mm256_max_epu32(big, _mm256_add_epi32(ww, ww));
            /* the matrix's longest column: the squares' sums (x + y) + z of the three, the largest's root */
            const __m256 a = _mm256_mul_ps(M0, M0), b = _mm256_mul_ps(M1, M1), d = _mm256_mul_ps(M2, M2);
            const __m256 t0 = _mm256_unpacklo_ps(a, b), t1 = _mm256_unpackhi_ps(a, b);
            const __m256 s = _mm256_add_ps(_mm256_add_ps(_mm256_shuffle_ps(t0, d, _MM_SHUFFLE(0, 0, 1, 0)), _mm256_shuffle_ps(t0, d, _MM_SHUFFLE(1, 1, 3, 2))),
                                           _mm256_shuffle_ps(t1, d, _MM_SHUFFLE(2, 2, 1, 0)));
            const __m256 s2 = _mm256_max_ps(_mm256_max_ps(s, _mm256_permute_ps(s, 1)), _mm256_permute_ps(s, 2));
            const __m128 la = r10_sqrt(_mm256_castps256_ps128(s2)), lb = rb == ra ? la : r10_sqrt(_mm256_extractf128_ps(s2, 1));
            X = _mm256_mul_ps(_mm256_castsi256_ps(r), _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_permute_ps(la, 0)), _mm_permute_ps(lb, 0), 1));
        } else {
            const __m256 f = _mm256_cvtepi32_ps(_mm256_and_si256(W, lo16));
            /* the word times 2^-31, cut to 24 bits; its low half times 2^-15 */
            const __m256 E = _mm256_mul_ps(_mm256_fmadd_ps(_mm256_cvtepi32_ps(_mm256_srli_epi32(W, 16)), k15, _mm256_mul_ps(f, k31)), S);
            C = _mm256_fmadd_ps(_mm256_mul_ps(f, k15), S, B);
            X = _mm256_add_ps(_mm256_add_ps(_mm256_and_ps(mag, _mm256_mul_ps(M0, _mm256_permute_ps(E, 0x00))),
                                            _mm256_and_ps(mag, _mm256_mul_ps(M1, _mm256_permute_ps(E, 0x55)))),
                              _mm256_and_ps(mag, _mm256_mul_ps(M2, _mm256_permute_ps(E, 0xAA))));
        }
        R = _mm256_mul_ps(M0, _mm256_permute_ps(C, 0x00));
        R = _mm256_fmadd_ps(M1, _mm256_permute_ps(C, 0x55), R);
        R = _mm256_fmadd_ps(M2, _mm256_permute_ps(C, 0xAA), R);
        R = _mm256_add_ps(R, _mm256_castsi256_ps(m3));
        top = _mm256_max_ps(top, _mm256_add_ps(R, X));
        bot = _mm256_min_ps(_mm256_sub_ps(R, X), bot);
        i += 2u;
    } while (i < n);
    if (r10_any_big(_mm_max_epu32(_mm256_castsi256_si128(big), _mm256_extracti128_si256(big, 1)), R10_BIG40)) return 0;
    const __m128 zero = _mm_setzero_ps();
    if (spheres) R10_COUNT(spheres); else R10_COUNT(boxes);
    if (joints > 1u) {
        R10_COUNT(many_joints);
        const __m128 t = _mm_max_ps(_mm256_castps256_ps128(top), _mm256_extractf128_ps(top, 1)), b = _mm_min_ps(_mm256_castps256_ps128(bot), _mm256_extractf128_ps(bot, 1));
        const __m128 half = _mm_set1_ps(0.5f);
        o->mid = _mm_add_ps(_mm_mul_ps(_mm_add_ps(b, t), half), zero);
        o->ext = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(t, b), half), zero);
    } else {
        o->mid = _mm_add_ps(_mm256_castps256_ps128(R), zero);
        o->ext = _mm_add_ps(_mm256_castps256_ps128(X), zero);
    }
    o->on = bits & 1u;
    /* does the last joint's matrix mirror */
    const __m128 v0 = _mm256_extractf128_ps(M0, 1), v1 = _mm256_extractf128_ps(M1, 1), v2 = _mm256_extractf128_ps(M2, 1);
#define R10_YZX(v) _mm_permute_ps(v, _MM_SHUFFLE(0, 0, 2, 1))
    const __m128 q = _mm_fnmadd_ps(v1, R10_YZX(v0), _mm_mul_ps(v0, R10_YZX(v1)));
    const __m128 t = _mm_mul_ps(v2, R10_YZX(q));
#undef R10_YZX
    const __m128 d = _mm_add_ss(_mm_add_ss(t, _mm_movehdup_ps(t)), _mm_movehl_ps(t, t));
    o->mirror = (uint32_t)_mm_comigt_ss(zero, d);
    return 1;
}
/* the same through the lifted function, its results by way of the frame at sp */
R10_N void r10_bounds_lifted(spu_context* c, __m128i sp, uint32_t A, uint32_t P, uint32_t I, uint32_t base, r10_box* o)
{
    uint8_t* const ls = c->ls;
    const uint32_t f = r10_w0(sp);
    R10_COUNT(bounds_lifted);
    r10_reg(c, 3, A); r10_reg(c, 4, P); r10_reg(c, 5, I + 30304u); r10_reg(c, 6, I + 1312u);
    r10_regv(c, 7, r10_q(ls, I + 0x70u)); r10_regv(c, 8, r10_q(ls, I + 0x80u)); r10_reg(c, 9, base);
    r10_reg(c, 10, f + 80u); r10_reg(c, 11, f + 64u); r10_reg(c, 12, f + 32u);
    R10_LIFTED(c, 75F0, sp, 0x8F18u);
    o->mid = _mm_castsi128_ps(r10_q(ls, f + 80u)); o->ext = _mm_castsi128_ps(r10_q(ls, f + 64u));
    o->on = ls[f + 32u]; o->mirror = c->gpr[3]._u32[0];
}

/* cuflt by 124 of a word and of its low half shifted up (a packed box's size and middle): as in r10_bounds */
R10_F void r10_unpack(__m128i w, __m128* size, __m128* mid)
{
    const __m128 f = _mm_cvtepi32_ps(_mm_and_si128(w, _mm_set1_epi32(0xFFFF)));
    *size = _mm_fmadd_ps(_mm_cvtepi32_ps(_mm_srli_epi32(w, 16)), _mm_set1_ps(0x1p-15f), _mm_mul_ps(f, _mm_set1_ps(0x1p-31f)));
    *mid = _mm_mul_ps(f, _mm_set1_ps(0x1p-15f));
}
/* cfltu by 157 of words 0-2 (word 3 is anything): below 2^15 and not negative the plain conversion of x * 2^16 */
R10_F __m128i r10_pack16(u128 x)
{
    const __m128i v = r10_v(x), w = _mm_and_si128(v, _mm_setr_epi32(-1, -1, -1, 0));
    if (__builtin_expect(!_mm_testz_si128(_mm_cmpgt_epi32(_mm_add_epi32(w, _mm_set1_epi32((int)0x80000000u)), _mm_set1_epi32((int)0xC6FFFFFFu)), _mm_set1_epi32(-1)), 0))
        return r10_v(spu_cfltu(x, 157));
    return _mm_cvttps_epi32(_mm_mul_ps(_mm_castsi128_ps(v), _mm_set1_ps(65536.0f)));
}

/* ---- a view's eight planes against a box ---- */
typedef struct r10_view { __m256 mx, my, mz, ox, oy, oz, nx, ny, nz; } r10_view;
/* 1: the planes at a made ready; 0: not as the game makes them */
R10_N int r10_view_get(const uint8_t* ls, uint32_t a, r10_view* v)
{
    const __m128i idx = _mm_set1_epi32(0x00010203), im = _mm_set1_epi32((int)0xE3E3E3E3u), b4 = _mm_set1_epi32(0x10101010), z = _mm_setzero_si128();
    __m128i bad = z; __m256i m[3], big = _mm256_setzero_si256();
    for (uint32_t k = 0; k < 3; k++) {   /* which corner: a select mask for planes 0-3, a shuffle pattern for 4-7 */
        const __m128i s = r10_q(ls, a + 32u * k), p = r10_q(ls, a + 32u * k + 16u), hi = _mm_cmpeq_epi32(_mm_and_si128(p, b4), b4);
        bad = _mm_or_si128(bad, _mm_xor_si128(_mm_srai_epi32(s, 31), s));
        bad = _mm_or_si128(bad, _mm_xor_si128(_mm_and_si128(p, im), idx));
        bad = _mm_or_si128(bad, _mm_xor_si128(_mm_and_si128(p, b4), _mm_and_si128(hi, b4)));
        m[k] = _mm256_inserti128_si256(_mm256_castsi128_si256(s), hi, 1);
    }
    if (!_mm_testz_si128(bad, bad)) return 0;
    v->mx = _mm256_castsi256_ps(m[0]); v->my = _mm256_castsi256_ps(m[1]); v->mz = _mm256_castsi256_ps(m[2]);
#define R10_P(f, x, y) { const __m256i q = r10_q2(ls, a + (x), a + (y)); big = _mm256_max_epu32(big, _mm256_add_epi32(q, q)); v->f = _mm256_castsi256_ps(q); }
    R10_P(ox, 0x60u, 0x90u) R10_P(oy, 0x70u, 0xA0u) R10_P(oz, 0x80u, 0xB0u)
    R10_P(nx, 0xC0u, 0xF0u) R10_P(ny, 0xD0u, 0x100u) R10_P(nz, 0xE0u, 0x110u)
#undef R10_P
    return !r10_any_big(_mm_max_epu32(_mm256_castsi256_si128(big), _mm256_extracti128_si256(big, 1)), R10_BIG60);
}
R10_N int r10_view_out_slow(const uint8_t* ls, uint32_t a, __m128i lo, __m128i hi)
{
    u128 q[18], d[2];
    R10_COUNT(view_slow);
    for (uint32_t i = 0; i < 18; i++) q[i] = r10_u(r10_q(ls, a + 16u * i));
    const u128 l[3] = {r10_u(_mm_shuffle_epi32(lo, 0)), r10_u(_mm_shuffle_epi32(lo, 0x55)), r10_u(_mm_shuffle_epi32(lo, 0xAA))};
    const u128 h[3] = {r10_u(_mm_shuffle_epi32(hi, 0)), r10_u(_mm_shuffle_epi32(hi, 0x55)), r10_u(_mm_shuffle_epi32(hi, 0xAA))};
    for (int s = 0; s < 2; s++) {
        u128 e[3];
        for (int k = 0; k < 3; k++) e[k] = spu_fs(s ? spu_shufb(l[k], h[k], q[2 * k + 1]) : spu_selb(l[k], h[k], q[2 * k]), q[6 + 3 * s + k]);
        d[s] = spu_fma(e[2], q[14 + 3 * s], spu_fma(e[1], q[13 + 3 * s], spu_fm(e[0], q[12 + 3 * s])));
    }
    const u128 thr = r10_u(r10_q(ls, 0x2D420u));
    const __m128i out = _mm_or_si128(r10_v(spu_fcgt(thr, d[0])), r10_v(spu_fcgt(thr, d[1])));
    return !_mm_testz_si128(out, out);
}
/* 0x4040: is the box (lo, hi) seen from eye past the view's occluders of five planes; -1: big numbers */
R10_N int r10_seen5(const uint8_t* ls, uint32_t J, uint32_t v, __m128i lo, __m128i hi, __m128i eye)
{
    const uint32_t n = r10_w(ls, 0xEC80u + 4u * v);
    uint32_t a = J + 4608u * v;
    if (!n) return 1;
    if (n > 4096u || a > SPU_LS_SIZE - 96u * n) return -1;
    if (r10_any_big(_mm_and_si128(_mm_add_epi32(eye, eye), _mm_setr_epi32(-1, -1, -1, 0)), R10_BIG60)) return -1;
#define R10_BC(q, k) _mm256_castsi256_ps(_mm256_broadcastd_epi32(_mm_shuffle_epi32(q, k)))
    const __m256 lx = R10_BC(lo, 0), ly = R10_BC(lo, 0x55), lz = R10_BC(lo, 0xAA), hx = R10_BC(hi, 0), hy = R10_BC(hi, 0x55), hz = R10_BC(hi, 0xAA);
    const __m256 ex = R10_BC(eye, 0), ey = R10_BC(eye, 0x55), ez = R10_BC(eye, 0xAA);
    for (uint32_t i = 0; i < n; i++, a += 96u) {
        /* planes 0-3 and 4: words (corner bits, x, y, z); the sixth quadword: plane 4's own origin */
        const __m256i r0 = r10_q2(ls, a, a + 64u), r1 = r10_q2(ls, a + 16u, a + 64u), r2 = r10_q2(ls, a + 32u, a + 64u), r3 = r10_q2(ls, a + 48u, a + 64u);
        const __m128i o5 = r10_q(ls, a + 80u);
        const __m256i t0 = _mm256_unpacklo_epi32(r0, r1), t1 = _mm256_unpackhi_epi32(r0, r1), t2 = _mm256_unpacklo_epi32(r2, r3), t3 = _mm256_unpackhi_epi32(r2, r3);
        const __m256i cb = _mm256_unpacklo_epi64(t0, t2), px = _mm256_unpackhi_epi64(t0, t2), py = _mm256_unpacklo_epi64(t1, t3), pz = _mm256_unpackhi_epi64(t1, t3);
        const __m256i mm = _mm256_max_epu32(_mm256_max_epu32(_mm256_add_epi32(px, px), _mm256_add_epi32(py, py)), _mm256_add_epi32(pz, pz));
        const __m128i oo = _mm_and_si128(_mm_add_epi32(o5, o5), _mm_setr_epi32(-1, -1, -1, 0));
        if (r10_any_big(_mm_max_epu32(_mm_max_epu32(_mm256_castsi256_si128(mm), _mm256_extracti128_si256(mm, 1)), oo), R10_BIG60)) return -1;
        const __m256 vx = _mm256_blendv_ps(hx, lx, _mm256_castsi256_ps(_mm256_slli_epi32(cb, 29))), vy = _mm256_blendv_ps(hy, ly, _mm256_castsi256_ps(_mm256_slli_epi32(cb, 30)));
        const __m256 vz = _mm256_blendv_ps(hz, lz, _mm256_castsi256_ps(_mm256_slli_epi32(cb, 31)));
        const __m256 dx = _mm256_sub_ps(vx, _mm256_blend_ps(ex, R10_BC(o5, 0), 0xF0)), dy = _mm256_sub_ps(vy, _mm256_blend_ps(ey, R10_BC(o5, 0x55), 0xF0));
        const __m256 dz = _mm256_sub_ps(vz, _mm256_blend_ps(ez, R10_BC(o5, 0xAA), 0xF0));
        const __m256 s = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(dx, _mm256_castsi256_ps(px)), _mm256_mul_ps(dy, _mm256_castsi256_ps(py))), _mm256_mul_ps(dz, _mm256_castsi256_ps(pz)));
        if (!_mm256_movemask_ps(_mm256_cmp_ps(s, _mm256_setzero_ps(), _CMP_LT_OQ))) return 0;
    }
    return 1;
}
/* 0x41B0: is the sphere (x, y, z, radius) seen past the view's occluders of five planes; -1: big numbers */
R10_N int r10_seen_sphere(const uint8_t* ls, uint32_t J, uint32_t v, __m128i s4)
{
    const uint32_t n = r10_w(ls, 0xEC80u + 4u * v);
    uint32_t a = J + 3840u * v;
    if (!n) return 1;
    if (n > 4096u || a > SPU_LS_SIZE - 80u * n) return -1;
    if (r10_any_big(_mm_add_epi32(s4, s4), R10_BIG60)) return -1;
    const __m256 sx = R10_BC(s4, 0), sy = R10_BC(s4, 0x55), sz = R10_BC(s4, 0xAA), sr = R10_BC(s4, 0xFF);
    for (uint32_t i = 0; i < n; i++, a += 80u) {
        const __m256i r0 = r10_q2(ls, a, a + 64u), r1 = r10_q2(ls, a + 16u, a + 64u), r2 = r10_q2(ls, a + 32u, a + 64u), r3 = r10_q2(ls, a + 48u, a + 64u);
        const __m256i mm = _mm256_max_epu32(_mm256_max_epu32(_mm256_add_epi32(r0, r0), _mm256_add_epi32(r1, r1)), _mm256_max_epu32(_mm256_add_epi32(r2, r2), _mm256_add_epi32(r3, r3)));
        if (r10_any_big(_mm_max_epu32(_mm256_castsi256_si128(mm), _mm256_extracti128_si256(mm, 1)), R10_BIG60)) return -1;
        const __m256i t0 = _mm256_unpacklo_epi32(r0, r1), t1 = _mm256_unpackhi_epi32(r0, r1), t2 = _mm256_unpacklo_epi32(r2, r3), t3 = _mm256_unpackhi_epi32(r2, r3);
        const __m256 px = _mm256_castsi256_ps(_mm256_unpacklo_epi64(t0, t2)), py = _mm256_castsi256_ps(_mm256_unpackhi_epi64(t0, t2));
        const __m256 pz = _mm256_castsi256_ps(_mm256_unpacklo_epi64(t1, t3)), pw = _mm256_castsi256_ps(_mm256_unpackhi_epi64(t1, t3));
        const __m256 d = _mm256_add_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(sx, px), _mm256_mul_ps(sy, py)), _mm256_mul_ps(sz, pz)), pw);
        if (!_mm256_movemask_ps(_mm256_cmp_ps(sr, d, _CMP_GT_OQ))) return 0;
    }
    return 1;
}

/* ---- 0x89E0 ---- */
/* how far the part's own point lies along the view (0x8D30-0x8E8C): V the view, mat the joint's matrix; the helpers' floats */
R10_N uint32_t r10_depth(const uint8_t* ls, uint32_t V, uint32_t mat)
{
    R10_COUNT(depth);
#define R10_K(x) r10_u(_mm_set1_epi32((int)(x)))
#define R10_DOT3(t) ({ const u128 t_ = (t); const __m128i v_ = r10_v(t_); \
        spu_fa(spu_fa(t_, r10_u(_mm_shuffle_epi32(v_, 0x55))), r10_u(_mm_shuffle_epi32(v_, 0xAA))); })   /* word 0: (x + y) + z */
#define R10_SPL(t) r10_u(_mm_shuffle_epi32(r10_v(t), 0))
    const u128 eye = r10_u(r10_q(ls, V + 0xE0u)), dir = r10_u(r10_q(ls, V + 0xF0u));
    const u128 r52 = r10_u(_mm_xor_si128(r10_q(ls, mat + 0x20u), _mm_set1_epi32((int)0x80000000u)));
    const u128 r46 = spu_fs(r10_u(r10_q(ls, mat + 0x30u)), eye);
    const u128 r60 = R10_SPL(R10_DOT3(spu_fm(r52, r52)));
    const u128 r53 = spu_fcgt(r60, R10_K(0x0DA2425F)), r58 = spu_fi(r60, spu_frsqest(r60));
    const u128 r57 = spu_fnms(r60, spu_fm(r58, r58), R10_K(0x3F800000));
    const u128 r55 = spu_fm(r52, spu_fma(r57, spu_fm(r58, R10_K(0x3F000000)), r58));
    const __m128i xyz = _mm_setr_epi32(-1, -1, -1, 0);
    const u128 r47 = r10_u(_mm_and_si128(_mm_blendv_epi8(r10_v(r52), r10_v(r55), r10_v(r53)), xyz));
    const u128 r3 = R10_SPL(R10_DOT3(spu_fm(dir, r47))), r4 = R10_SPL(R10_DOT3(spu_fm(r46, r47)));
    u128 r15 = eye;
    if (r3._u32[0] & 0x7F800000u) {
        const u128 r79 = spu_fi(r3, spu_frest(r3)), r7 = spu_fma(spu_fnms(r79, r3, R10_K(0x3F800000)), r79, r79);
        r15 = spu_fma(dir, spu_fma(r7, r4, R10_K(0)), eye);
    }
    const __m128i p = r10_v(r15);
    u128 r = spu_fm(r10_u(r10_q(ls, V + 0x40u)), r10_u(_mm_shuffle_epi32(p, 0)));
    r = spu_fma(r10_u(r10_q(ls, V + 0x50u)), r10_u(_mm_shuffle_epi32(p, 0x55)), r);
    r = spu_fma(r10_u(r10_q(ls, V + 0x60u)), r10_u(_mm_shuffle_epi32(p, 0xAA)), r);
    r = spu_fma(r10_u(r10_q(ls, V + 0x70u)), R10_K(0x3F800000), r);
    return r._u32[2];
}
/* the constants of the module the lifted code loads and the code here has built in */
R10_F int r10_consts(const uint8_t* ls)
{
    static const uint8_t k[16 * 10] __attribute__((aligned(16))) = {
        4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19,                               /* 0xAD40: words y z w x' */
        8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23,                           /* 0xAD50 */
        0, 0, 0x7F, 0xFF, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                                   /* 0xADB0 */
        0x7F, 0x7F, 0xFF, 0xFF, 0x7F, 0x7F, 0xFF, 0xFF, 0x7F, 0x7F, 0xFF, 0xFF, 0, 0, 0, 0,     /* 0xADD0 */
        0xFF, 0x7F, 0xFF, 0xFF, 0xFF, 0x7F, 0xFF, 0xFF, 0xFF, 0x7F, 0xFF, 0xFF, 0, 0, 0, 0,     /* 0xADE0 */
        0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3,                                         /* 0xAE50 */
        4, 5, 6, 7, 4, 5, 6, 7, 4, 5, 6, 7, 4, 5, 6, 7,                                         /* 0xAE60 */
        8, 9, 10, 11, 8, 9, 10, 11, 8, 9, 10, 11, 8, 9, 10, 11,                                 /* 0xAE70 */
        0x80, 0, 0, 0, 0x80, 0, 0, 0, 0x80, 0, 0, 0, 0x80, 0, 0, 0,                             /* 0xAE80 */
        4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 0, 1, 2, 3,                                       /* 0xB010 */
    };
    static const uint16_t at[10] = {0xAD40, 0xAD50, 0xADB0, 0xADD0, 0xADE0, 0xAE50, 0xAE60, 0xAE70, 0xAE80, 0xB010};
    __m128i d = _mm_setzero_si128();
    for (int i = 0; i < 10; i++) d = _mm_or_si128(d, _mm_xor_si128(_mm_loadu_si128((const __m128i*)(ls + at[i])), _mm_load_si128((const __m128i*)(k + 16 * i))));
    return _mm_testz_si128(d, d);
}
static int rj10_parts_89e0(spu_context* c)
{
    uint8_t* const ls = c->ls;
    u128* const g = c->gpr;
    const uint32_t J = g[3]._u32[0], sp1 = g[1]._u32[0];
    if (!r10_ready(c, J, sp1, 0x2000u) || !r10_consts(ls)) return 0;
    const uint32_t os = ls[J + 21436u], ms = ls[J + 21437u];
    if (os > 1u || ms > 1u || ls[J + 21425u] > 31u || ls[J + 20259u] > 4u) return 0;
    uint32_t slot = os ^ 1u;                       /* the object that is loaded; the other one may be loading */
    const uint32_t I = R10_INST(J, slot), M = R10_BATCH(J, ms ^ 1u);
    /* the registers and places the code before 0x89E0 (0x8978) made */
    if (g[85]._u32[0] != J || g[110]._u32[0] != g[4]._u32[0] || g[126]._u32[0] != 0x89E0u) return 0;
    if (r10_h(ls, M) > 16u || r10_h(ls, I + 0xBEu) > 16u || r10_h(ls, R10_INST(J, os) + 0xBEu) > 16u) return 0;
    if (r10_h(ls, I + 0xB4u) > 8192u || r10_h(ls, R10_INST(J, os) + 0xB4u) > 8192u) return 0;
    const __m128i r0 = _mm_load_si128((const __m128i*)&g[0]), r1 = _mm_load_si128((const __m128i*)&g[1]);
    const __m128i sp = _mm_add_epi32(r1, _mm_set1_epi32(-816));
    const uint32_t f = r10_w0(sp);
    r10_sq(ls, sp1 + 16u, r0);
    const uint32_t strd = r10_h(ls, I + 0x40u);   /* joints a level of detail */
    uint32_t moved = 0, idle = ~0u;
    r10_next(ls, J, slot);
    if (!r10_h(ls, R10_BATCH(J, ms))) moved = 1;   /* no parts left */
    if (moved && r10_w(ls, J + 0x1E680u)) {        /* on to the next object */
        slot ^= 1u;
        r10_sw(ls, J + 21428u, 0);
        r10_pump(c, &idle, sp, J, 0, 1, slot, 0, 1);
        if (r10_h(ls, R10_INST(J, slot) + 0xBEu) <= 16u && r10_h(ls, R10_INST(J, slot) + 0xB4u) <= 8192u) r10_next(ls, J, slot);
        else { R10_COUNT(next_lifted); r10_reg(c, 3, J); r10_reg(c, 4, slot); R10_LIFTED(c, 6160, sp, 0x8B48u); }
    }
    uint32_t V = 0;   /* the view the distances are along */
    { const uint32_t x = ls[J + 20258u]; if (x) V = J + 18720u + 384u * ls[J + 18637u + 8u * (x - 1u)]; }
    memset(ls + J + 18432u, 0, 8);   /* a mask of the parts for each view */
    uint32_t out = 0, seen = 0, ready = 0, odd = 0;
    uint16_t from[16], part[16];
    r10_view view[4];
    uint32_t n = r10_h(ls, M);
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t A = M + 48u + 80u * k, B = M + 1328u + 48u * k, p = r10_h(ls, M + 2u + 2u * k);
        const uint32_t base = strd * ls[A + 0x22u], bit = base + r10_h(ls, A + 0x2Cu);
        if (!(r10_b(ls, I + 30240u + (bit >> 3)) >> (bit & 7u) & 1u)) continue;
        if (r10_pump(c, &idle, sp, J, 1, 1, slot, 0, 0)) ready = odd = 0;
        /* the distance */
        uint32_t far = r10_w(ls, A + 0x38u);
        if (!(far & 0x7F800000u)) far = 0x7F7FFFFFu;
        r10_sw(ls, B + 0x14u, far);
        if (V && far == 0x7F7FFFFFu && r10_h(ls, A + 0x30u) != 0xFFFFu)
            r10_sw(ls, B + 0x14u, r10_depth(ls, V, I + 1312u + (((r10_h(ls, A + 0x30u) + base) & 0xFFFFu) << 6)));
        /* the box */
        const uint32_t flags = ls[I + 0x68u];
        __m128i mid, ext, ball;
        const __m128i b0 = r10_q(ls, B);
        if (r10_w(ls, B + 12u) & 0x7F800000u) {   /* the game made it */
            if (!(flags & 1u)) {
                const u128 s = r10_u(r10_q(ls, I + 0x70u));
                __m128 e, m; r10_unpack(b0, &e, &m);
                ext = r10_v(spu_fm(r10_u(_mm_castps_si128(e)), s));
                mid = r10_v(spu_fma(r10_u(_mm_castps_si128(m)), s, r10_u(r10_q(ls, I + 0x80u))));
            } else { ext = _mm_shuffle_epi32(b0, 0xFF); mid = b0; }
            ball = _mm_blend_epi16(mid, _mm_shuffle_epi32(b0, 0xFF), 0xC0);
        } else {
            r10_box o;
            const uint32_t P = r10_h(ls, A + 0x28u) > 1u ? r10_w(ls, M + 10288u + 4u * k) : A;
            if (!r10_bounds(ls, A, P, I + 30304u, I + 1312u, r10_q(ls, I + 0x70u), r10_q(ls, I + 0x80u), base, &o)) r10_bounds_lifted(c, sp, A, P, I, base, &o);
            ext = _mm_castps_si128(o.ext); mid = _mm_castps_si128(o.mid);
            const u128 x = r10_u(ext), y = r10_u(_mm_shuffle_epi32(ext, 0x55)), z = r10_u(_mm_shuffle_epi32(ext, 0xAA));
            const u128 xy = spu_selb(y, x, spu_fcgt(x, y)), w = spu_selb(z, xy, spu_fcgt(xy, z));
            const uint32_t r = (spu_fm(w, r10_u(_mm_set1_epi32(0x3FB4FDF3)))._u32[0] & ~3u) | (ls[A + 0x1Du] & 3u);
            const __m128i rr = _mm_set1_epi32((int)r);
            ball = _mm_blend_epi16(mid, rr, 0xC0);
            if (!(flags & 1u)) {   /* packed: 16 bits a word */
                const u128 s = r10_u(r10_q(ls, I + 0x90u));
                const __m128i e16 = r10_pack16(spu_fm(r10_u(ext), s)), m16 = r10_pack16(spu_fma(r10_u(mid), s, r10_u(r10_q(ls, I + 0xA0u))));
                r10_sq(ls, B, _mm_blend_epi16(_mm_or_si128(_mm_slli_epi32(e16, 16), m16), rr, 0xC0));
            } else { r10_sq(ls, B, ball); ext = rr; }
            ls[B + 0x1Cu] = (uint8_t)((ls[B + 0x1Cu] & 0x3Fu) | (o.mirror << 6 & 0x40u) | (o.on << 7 & 0x80u));
            const uint32_t O = M + 1328u + 48u * out;   /* the records that changed, packed together, for the DMA below */
            if (O != B) memcpy(ls + O, ls + B, 48);
            from[out++] = (uint16_t)k;
        }
        ls[B + 0x1Eu] = 0;
        n = r10_h(ls, M);
        const __m128i hi = r10_v(spu_fa(r10_u(mid), r10_u(ext))), lo = r10_v(spu_fs(r10_u(mid), r10_u(ext)));
        if (r10_b(ls, I + 31440u + (p >> 3)) >> (p & 7u) & 1u) continue;
        uint32_t want = r10_w(ls, I + 0x64u);
        const uint32_t nv = ls[J + 20259u];
        const int small = !r10_any_big(_mm_max_epu32(_mm_add_epi32(hi, hi), _mm_add_epi32(lo, lo)), R10_BIG60);
        const __m256 lx = R10_BC(lo, 0), ly = R10_BC(lo, 0x55), lz = R10_BC(lo, 0xAA), hx = R10_BC(hi, 0), hy = R10_BC(hi, 0x55), hz = R10_BC(hi, 0xAA);
        const __m256 thr = _mm256_castsi256_ps(_mm256_broadcastsi128_si256(r10_q(ls, 0x2D420u)));
        uint32_t views = 0;
        for (uint32_t v = 0; v < nv; v++, want >>= 1) {
            if (!(want & 1u)) continue;
            const uint32_t planes = J + 20272u + 288u * v;
            if (!(ready >> v & 1u)) {
                ready |= 1u << v;
                if (v > 3u || !r10_view_get(ls, planes, &view[v]) || r10_any_big(_mm_add_epi32(_mm256_castsi256_si128(_mm256_castps_si256(thr)), _mm256_castsi256_si128(_mm256_castps_si256(thr))), (int)0xFF000000u)) odd |= 1u << v;
            }
            int gone;
            if (small && !(odd >> v & 1u)) {
                const r10_view* const w = &view[v];
                const __m256 dx = _mm256_sub_ps(_mm256_blendv_ps(lx, hx, w->mx), w->ox), dy = _mm256_sub_ps(_mm256_blendv_ps(ly, hy, w->my), w->oy);
                const __m256 dz = _mm256_sub_ps(_mm256_blendv_ps(lz, hz, w->mz), w->oz);
                const __m256 d = _mm256_fmadd_ps(dz, w->nz, _mm256_fmadd_ps(dy, w->ny, _mm256_mul_ps(dx, w->nx)));
                gone = _mm256_movemask_ps(_mm256_cmp_ps(thr, d, _CMP_GT_OQ)) != 0;
            } else gone = r10_view_out_slow(ls, planes, lo, hi);
            if (gone) { R10_COUNT(view_out); continue; }
            R10_COUNT(view_in);
            if (flags & 4u) {   /* and the occluders */
                int see;
                if (flags & 32u) {
                    const __m128i eye = r10_q(ls, J + 18720u + 384u * v + 0xE0u);
                    see = small ? r10_seen5(ls, J, v, lo, hi, eye) : -1;
                    if (see < 0) {
                        R10_COUNT(seen5_lifted);
                        r10_reg(c, 3, v); r10_reg(c, 4, J); r10_regv(c, 5, lo); r10_regv(c, 6, hi); r10_regv(c, 7, eye);
                        R10_LIFTED(c, 4040, sp, 0x9330u);
                        see = (int)(g[3]._u32[0] & 1u);
                    }
                } else {
                    see = r10_seen_sphere(ls, J, v, ball);
                    if (see < 0) {
                        R10_COUNT(sphere_lifted);
                        r10_reg(c, 3, v); r10_regv(c, 4, ball); r10_reg(c, 5, J);
                        R10_LIFTED(c, 41B0, sp, 0x9A58u);
                        see = (int)((g[3]._u32[0] ^ 1u) & 1u);
                    }
                }
                if (see) R10_COUNT(seen); else { R10_COUNT(hidden); continue; }
            }
            views |= 1u << v;
        }
        if (views) {
            for (uint32_t v = 0; v < nv; v++) if (views >> v & 1u) r10_sh(ls, J + 18432u + 2u * v, r10_h(ls, J + 18432u + 2u * v) | (uint32_t)(1ull << seen));
            ls[B + 0x1Eu] = (uint8_t)views;
            part[seen++] = (uint16_t)p;
        }
    }
    r10_pump(c, &idle, sp, J, 1, 1, slot, 0, 0);
    if (out) {   /* the records back to the object, neighbours in one list element */
        const uint32_t L = M + 10352u, to = r10_w(ls, I + 0x1Cu);
        uint32_t at = L, was = to + r10_h(ls, M + 2u + 2u * from[0]) * 48u;
        memset(ls + L, 0, 128);
        r10_sw(ls, at, 48u); r10_sw(ls, at + 4u, was);
        at += 8u;
        for (uint32_t i = 1; i < out; i++) {
            const uint32_t ea = to + r10_h(ls, M + 2u + 2u * from[i]) * 48u;
            r10_sw(ls, at, 48u); r10_sw(ls, at + 4u, ea);
            if (ea == was + 48u) r10_grow(ls, at - 8u, 48u); else at += 8u;
            was = ea;
        }
        r10_list(c, &idle, L, M + 1328u, (at - L) >> 3, ls[J + 21425u], 37u);
    }
    r10_pump(c, &idle, sp, J, 1, 1, slot, 0, 0);
    if (seen) {   /* the draw record: its description at f + 160 */
        memcpy(ls + f + 172u, ls + J + 18432u, 8);
        for (uint32_t i = 0; i < 4; i++) { const uint32_t b = ls[I + 105u + i]; ls[f + 180u + i] = (uint8_t)b; memcpy(ls + f + 256u + 4u * i, ls + I + 216u + 4u * b, 4); }
        r10_sh(ls, f + 186u, seen);
        memcpy(ls + f + 188u, ls + I + 0xB4u, 2);
        for (uint32_t i = 0; i < seen; i++) r10_sh(ls, f + 190u + 2u * i, part[i]);
        const uint32_t fl = ls[I + 0x68u];
        r10_sw(ls, f + 0xA0u, 0);
        memcpy(ls + f + 0xA4u, ls + I + 0x10u, 4); memcpy(ls + f + 0xA8u, ls + I + 0x24u, 4);
        memcpy(ls + f + 0xDEu, ls + I + 0x40u, 2);
        memcpy(ls + f + 0xE0u, ls + I + 0x1Au, 2); memcpy(ls + f + 0xE4u, ls + I + 0x50u, 4); memcpy(ls + f + 0xE8u, ls + I + 0x30u, 4); r10_sw(ls, f + 0xECu, 0);
        memcpy(ls + f + 0xF0u, ls + I + 0x14u, 4); memcpy(ls + f + 0xF4u, ls + I + 0x28u, 4); memcpy(ls + f + 0xF8u, ls + I + 0x1Cu, 4); memcpy(ls + f + 0xFCu, ls + I + 0xD0u, 4);
        memcpy(ls + f + 0x110u, ls + I + 0x54u, 8); memcpy(ls + f + 0x118u, ls + I + 0x60u, 4); r10_sw(ls, f + 0x11Cu, 0x3F800000u);
        r10_sw(ls, f + 0x120u, 0);
        ls[f + 0x124u] = ls[I + 0xB7u]; ls[f + 0x125u] = 127;
        ls[f + 0x126u] = (uint8_t)((ls[f + 0x126u] & 15u) | (fl << 3 & 0xE0u) | ((fl | fl >> 1) & 1u) << 4);
        r10_sh(ls, f + 0x128u, 0xFFFFu);
        memcpy(ls + f + 0x30u, ls + J + 21620u, 4);
        const __m128i q = r10_q(ls, J + 21568u), q2 = r10_q(ls, J + 21616u);
        r10_regv(c, 3, _mm_load_si128((const __m128i*)&g[110]));
        r10_regv(c, 4, q); r10_regv(c, 5, _mm_shuffle_epi32(q, 0x39)); r10_regv(c, 6, _mm_slli_epi32(_mm_shuffle_epi32(q, 0x4E), 10));
        r10_regv(c, 7, _mm_add_epi32(sp, _mm_set1_epi32(160))); r10_reg(c, 8, 144); r10_reg(c, 9, 1);
        r10_regv(c, 10, _mm_add_epi32(sp, _mm_set1_epi32(48))); r10_regv(c, 11, _mm_shuffle_epi32(q2, 0x39));
        r10_reg(c, 12, 0); r10_reg(c, 13, 0); r10_reg(c, 14, 0); r10_reg(c, 15, 0);
        R10_LIFTED(c, 5B00, sp, 0x9728u);
        idle = ~0u;
    }
    if (r10_h(ls, R10_BATCH(J, ls[J + 21437u]))) r10_pump(c, &idle, sp, J, 1, 0, slot, 1, 0);   /* the next batch, to its end */
    ls[J + 21437u] = ls[J + 21437u] == 0;
    r10_sw(ls, J + 21432u, 0);
    /* back to 0x89E0's caller: the registers 0x8978 saved */
    r10_regv(c, 0, r0); r10_regv(c, 1, r1);
    r10_reg(c, 3, moved);
    static const struct { uint8_t r; uint16_t at; } sv[] = {{80, 0x10}, {81, 0x20}, {82, 0x30}, {85, 0x60}, {87, 0x80}, {88, 0x90}, {98, 0x130}, {102, 0x170}, {109, 0x1E0}, {110, 0x1F0}, {126, 0x200}};
    for (unsigned i = 0; i < sizeof sv / sizeof *sv; i++) r10_regv(c, sv[i].r, r10_q(ls, sp1 - sv[i].at));
    R10_DONE(c, sp1, 1);
    return 1;
}
#else
static int rj10_pump_8820(spu_context* c) { (void)c; return 0; }
static int rj10_next_6160(spu_context* c) { (void)c; return 0; }
static int rj10_parts_89e0(spu_context* c) { (void)c; return 0; }
#endif
#endif
