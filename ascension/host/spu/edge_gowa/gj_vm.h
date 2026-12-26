/* GeneralJob's animation (jobmod_759dedc8269b): the loop over its command lists, 0xD46C, with most commands' handlers.
 *
 * The job unpacks key frames, turns packed quaternions into full ones, blends poses, walks the joints' tree and makes the
 * matrices: 62 small handlers (table at 0xE850) called from a list of commands. A command is two bytes (argument count, number)
 * and up to 8 halves, offsets with a base's number (four bases at 0xE9D0); the next one's address is in r81. The handlers are
 * short, so a large part of the job's time went into what lies between them: the indirect branch and return, the volatile
 * registers through memory, and frames put on the stack and taken off.
 *
 * The native runs commands from the entry of the loop's body on, for as long as it has a handler (gj_tab) and that handler is
 * the one the game's table names; at the first other command it leaves r81 there and the lifted code goes on (kind
 * entrada_segue: the lifted loop's own next instruction). Left to the lifted code: the commands with transfers or a call out
 * (0 outside a list, 1, 3 to 7), and the ones the captured fight does not use.
 *
 * gj_ops_gen.h is made by tools/spu_region.py from the same instructions, --batch: runs of float operations are done with the
 * host's and tested once; when a value is out of the host's range the run is done again as spu_helpers.h does it. So the results
 * are the lifted code's, bit for bit, for all inputs.
 *
 * Dead, and not as the lifted code leaves it: registers 2 to 79 (volatile; the loop reads none of them at its head) and the
 * stack below the stack pointer. The loops' first passes compute on leftovers of those registers and drop the result; the
 * native has a fixed value there (--left). 0x4980 is given what the caller has in the registers it keeps (gj_w_4980).
 *
 * It declines (and the lifted code runs) when the stack pointer is not a multiple of 16, a constant of the module that is built
 * in is not as in the game (compared at each entry, before the first command), or the runtime's journal is on. A pending
 * interrupt ends the native between two commands, and the lifted code takes it at its next transfer.
 *
 * Off: GOWA_EDGE_OFF=GJ, or live with the lab's "edge disable GJ/D46C". Test: tests/run_gj.sh (its REGEN=1 has the command line
 * that made the header). */
#ifndef GOWA_GJ_VM_H
#define GOWA_GJ_VM_H
#include "gj_ops_gen.h"
#if EDGE_NATIVE_CHECK
#define GJ_COMPARING() (g_edge_mode == 2)
#else
#define GJ_COMPARING() 0
#endif
typedef void (*gj_op)(spu_context* ctx, uint8_t* ls, __m128i r3, __m128i r4);
#define GJ_LINK _mm_set1_epi32(0xD46C)
#define GJ_SP ctx->gpr[1]._u32[0]
#define GJ_R(n) spu_xld(ctx, n)
static void gj_w_7540(spu_context* ctx, uint8_t* ls, __m128i a, __m128i b) { gj_07540(ctx, ls, GJ_LINK, GJ_SP, a, b, spu_xld(ctx, 81)); }
static void gj_w_7840(spu_context* ctx, uint8_t* ls, __m128i a, __m128i b) { gj_07840(ctx, ls, GJ_LINK, GJ_SP, a, b); }
static void gj_w_6B18(spu_context* ctx, uint8_t* ls, __m128i a, __m128i b) { gj_06B18(ctx, ls, 0xD46Cu, a, b); }
static void gj_w_B240(spu_context* ctx, uint8_t* ls, __m128i a, __m128i b) { gj_0B240(ctx, ls, GJ_LINK, GJ_SP, a, b); }
static void gj_w_9F80(spu_context* ctx, uint8_t* ls, __m128i a, __m128i b) { gj_09F80(ctx, ls, GJ_LINK, GJ_SP, a, b); }
static void gj_w_4980(spu_context* ctx, uint8_t* ls, __m128i a, __m128i b)
{   /* its loops' first pass works on what the caller has there */
    gj_04980(ctx, ls, GJ_LINK, GJ_SP, a, b, GJ_R(100), GJ_R(101), GJ_R(102), GJ_R(103), GJ_R(104), GJ_R(105), GJ_R(106), GJ_R(107), GJ_R(108), GJ_R(109), GJ_R(110),
             GJ_R(111), GJ_R(113), GJ_R(115));
}
/* by command: the handler's address in the game's table and the native */
static const struct { uint32_t at; gj_op fn; } gj_tab[62] = {
    [8] = { 0xDBD8, gj_0DBD8 }, [11] = { 0x63F8, gj_063F8 }, [12] = { 0x6628, gj_06628 },
    [15] = { 0x96B0, gj_096B0 }, [16] = { 0x9838, gj_09838 }, [21] = { 0x5DB8, gj_05DB8 }, [22] = { 0x5C08, gj_05C08 },
    [23] = { 0x6300, gj_06300 }, [24] = { 0x60A8, gj_060A8 }, [25] = { 0x5ED8, gj_05ED8 },
    [27] = { 0x6DC0, gj_06DC0 }, [28] = { 0x7000, gj_07000 }, [29] = { 0xAC80, gj_0AC80 }, [30] = { 0xAE90, gj_0AE90 },
    [31] = { 0x5AC0, gj_05AC0 }, [34] = { 0x7540, gj_w_7540 }, [35] = { 0x7840, gj_w_7840 }, [37] = { 0x7F18, gj_07F18 },
    [38] = { 0x5BA0, gj_05BA0 }, [39] = { 0x6B18, gj_w_6B18 }, [40] = { 0x9AD8, gj_09AD8 }, [41] = { 0xC948, gj_0C948 }, [43] = { 0xBB00, gj_0BB00 },
    [44] = { 0xBE20, gj_0BE20 }, [45] = { 0xCE28, gj_0CE28 }, [46] = { 0xBBE0, gj_0BBE0 }, [47] = { 0xBCD8, gj_0BCD8 }, [49] = { 0xC560, gj_0C560 },
    [51] = { 0x9F80, gj_w_9F80 }, [52] = { 0xB240, gj_w_B240 }, [53] = { 0x4980, gj_w_4980 }, [60] = { 0x7240, gj_07240 },
};
#ifndef GJ_NOTE
#define GJ_NOTE(op) ((void)0)
#define GJ_ALLOW(op) 1
#endif
/* the commands from r81 on, as many as there are natives for; the lifted code goes on at the next. */
static int gj_vm(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    if (GJ_COMPARING() || ctx->gpr[1]._u32[0] & 15u || g_spu_iojrn_ever) return 0;
    __m128i pc = spu_xld(ctx, 81); int n = 0, same = 0;
    for (;; n++) {
        if (SPU_X_IRQ(ctx)) break;               /* the lifted code takes it at its next transfer */
        const uint32_t a = (uint32_t)_mm_cvtsi128_si32(pc) & 0x3FFFFu;
        if (a & 1u || a > SPU_LS_SIZE - 32u) break;
        const __m128i be = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
        /* the command as a rotated quadword, its four words (r81 keeps all of them) */
        const __m128i w = spu_xv(spu_rotqby(rgn_lq(ctx, ls, a), spu_xu(pc)));
        const uint32_t op = ls[a + 1], cnt = ls[a], h = op < 62u ? rgn_l32(ls + 0xE850 + 4 * op) : 0u;
        if (cnt > 8u || op > 61u || !GJ_ALLOW(op)) break;
        RGN_RD(ls + a + 2, 16);
        const __m128i r3 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + a + 2)), be), r4 = spu_xv(rgn_lq(ctx, ls, 0xE9D0));
        const __m128i next = _mm_add_epi32(_mm_add_epi32(pc, _mm_set1_epi32(2)), _mm_slli_epi32(_mm_srli_epi32(w, 24), 1));
        const uint32_t sp = GJ_SP; const int inner = (op == 2u && h == 0xD4F8u) || (op == 0u && h == 0xD55Cu);
        if (!inner && (!gj_tab[op].fn || gj_tab[op].at != h)) break;
        if (!same) { if (!gj_consts(ls)) break; same = 1; }     /* the constants built in: asked once, no command writes there */
        GJ_NOTE(op);
        if (inner && op) {       /* a list inside: its place (argument 0) and its data's (argument 1); back here at its end */
            const __m128i r82 = _mm_srli_epi32(r3, 16), hi = _mm_set1_epi32((int)0xFFF0FFF0u);
            const __m128i in = _mm_add_epi32(spu_xv(spu_rotqby(spu_xu(r4), spu_xu(r82))), _mm_and_si128(r82, hi));
            const __m128i at = _mm_add_epi32(_mm_and_si128(r3, hi), spu_xv(spu_rotqby(spu_xu(r4), spu_xu(r3))));
            const __m128i r1 = spu_xld(ctx, 1), tab = spu_xv(rgn_lq(ctx, ls, 0xE850));
            rgn_sq(ctx, ls, sp + 0x10u, spu_xu(GJ_LINK)); rgn_sq(ctx, ls, sp - 0x50u, spu_xu(r1));
            const __m128i sn = _mm_add_epi32(r1, _mm_set1_epi32(-0x50)); spu_xst(ctx, 1, sn);
            rgn_sq(ctx, ls, sp - 0x30u, spu_xu(next)); rgn_sq(ctx, ls, sp - 0x20u, spu_xu(r4)); rgn_sq(ctx, ls, sp - 0x10u, spu_xu(tab));
            rgn_sq(ctx, ls, 0xE9D0, spu_xu(_mm_insert_epi32(_mm_insert_epi32(r4, _mm_cvtsi128_si32(in), 0), _mm_cvtsi128_si32(at), 3)));
            rgn_sq(ctx, ls, 0xE850, spu_xu(_mm_insert_epi32(tab, 0xD55C, 0)));
            pc = in; continue;
        }
        if (inner) {       /* the end of such a list */
            const __m128i was = spu_xv(rgn_lq(ctx, ls, sp + 0x30u)), tab = spu_xv(rgn_lq(ctx, ls, sp + 0x40u));
            pc = spu_xv(rgn_lq(ctx, ls, sp + 0x20u));
            spu_xst(ctx, 1, _mm_add_epi32(spu_xld(ctx, 1), _mm_set1_epi32(0x50)));
            rgn_sq(ctx, ls, 0xE9D0, spu_xu(_mm_blend_epi16(r4, was, 0xC3)));
            rgn_sq(ctx, ls, 0xE850, spu_xu(tab)); continue;
        }
        spu_xst(ctx, 81, next); gj_tab[op].fn(ctx, ls, r3, r4); pc = next;
    }
    if (!n) return 0;
    spu_xst(ctx, 81, pc); return 1;
}
#endif
