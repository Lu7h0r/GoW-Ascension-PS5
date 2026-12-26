/* PPU_VM_FAST: cheaper inline guest-access fast paths for a PPU_LEAN_STORES lift on x86-64.
 *
 * ppu_recomp.h includes this file in place of its own vm_read*_inl / vm_write*_inl / vm_stk_* definitions when the
 * lifted sources are built with -DPPU_VM_FAST (CMake: ASCENSION_PPU_VM_FAST) on x86-64, the lift is a
 * PPU_LEAN_STORES one and neither PPU_VM_INL_CHECKS nor PPU_NO_INLINE_LOADS/STORES is set. Every access gives the
 * same value, writes the same bytes and goes out of line under the same run-time conditions as the definitions it
 * replaces (the differences below are the cases where the out-of-line path is provably the same as the inline one).
 *
 * What changed, per access:
 *
 *  1. One move, byte swap folded in. The old fast paths had two copies of each access: an aligned one as a relaxed
 *     __atomic load/store (single-copy atomic, as on Cell) and an unaligned one through memcpy. On x86-64 both are
 *     one plain MOV of the same width, but the atomic form also stops LLVM from folding the byte swap into the move
 *     (MOVBE, which Zen 2 has), and the two copies left a dead `test` and often a branch behind. Here each access
 *     is one volatile access of a 1-byte-aligned type: a single MOV/MOVBE of exactly that width (x86-64 does it
 *     at any alignment and the compiler never splits, merges, drops or caches a volatile access), so aligned
 *     accesses stay single-copy atomic and spin-reads stay reads. Volatile orders these accesses among themselves
 *     at least as strictly as the relaxed atomics did.
 *
 *  2. Loads: the gcm ref-poll word (vm_inl_hle) is checked by 32-bit loads only. vm_read32 is the only
 *     out-of-line load that does anything at that word (GCM_REFPOLL: cellGcm_ref_on_poll before the read);
 *     vm_read8/16/64 there are plain reads, which the inline path is. Everything else in the out-of-line loads
 *     (null page, raw-SPU windows, end of mapping) is outside vm_inl_span, and the read diagnostics set
 *     vm_inl_span to 0.
 *
 *  3. Stores: the span check and the SPU reservation check only. The ref-poll word is not special to any
 *     out-of-line store (ppu_loader.cpp vm_write8..64: barrier watch, wtrace and the null page are diagnostics or
 *     outside the span, the raw-SPU registers are above 0xE0000000), so a store there inline writes what the
 *     out-of-line one would. The SPU_WTRACE window test is gone: vm_inl_refresh() (ppu_loader.cpp) sets vm_st_span
 *     to 0 while SPU_WTRACE is armed (it is also in the write-diagnostic list), so every store already goes out of
 *     line to the trace then; as plain globals the two wtrace words were re-read after every guest store.
 *
 *  4. The reservation bitmap is read as the aligned 32-bit word that holds the line's bit (bit l & 31 of word l >> 5,
 *     little-endian: the same bit as bit l & 7 of byte l >> 3), so the shift count needs no mask and the word is
 *     the shift's memory operand. An access that crosses into the next line still checks that line's bit too.
 *
 *  5. lvx / stvx (vm_raw_ld16 / vm_raw_st16): one move per doubleword; stvx gated like the scalar stores (below).
 *
 * Not changed: the byte-reversed accesses (VM_RAW_LD/ST), dcbz, stvlx/stvrx and vm_stk_run_ok (they keep the
 * definitions above this point in ppu_recomp.h), what is inlined (loads always, stores the compiler's call), the
 * out-of-line paths and every run-time switch (vm_inl_span, vm_st_span, vm_inl_hle, g_ppu_stk_map). */
#pragma once

/* PPU_VM_NEAR (v01.00, with PPU_VM_BARE; default 1, -DPPU_VM_NEAR=0: the code of before): three things that cost every
 * guest access instructions. Same values, same bytes, same order, and the same branches in the same places, so a
 * profile (IR-level PGO is keyed by the control flow) recorded before the change still applies to the lifted code.
 *
 *  1. Reservation check: the 16 bits of the map from the byte that holds the line's bit on, i.e. the marks of the 1 KB
 *     block the access starts in and of the next one, are compared with zero (mov, shr, cmp, jne) where the line's own
 *     bit was picked out and a second line looked for (mov x3, shr x2, and, shrx, cmp, jae, test, jne). Nearly every
 *     store of the game is nowhere near a line that an SPU has reserved. If one is, the exact test decides, for the
 *     line of the first and of the last byte (the same line when the access does not cross), as before. Where the
 *     compiler can tell that the access stays in its line (a fixed address, a quadword) there was no second branch, and
 *     there is none now: the exact bit at once.
 *     vm_stk_run_ok: likewise the marks of the 2 KB (4 KB for a run of over 1 KB) from the run's 1 KB block on; with a
 *     mark there the run's stores go out of line one by one, where each asks for its own line.
 *  2. vm_base and g_ppu_stk_map are hidden symbols to the lifted code: one load each, where their addresses came from
 *     the GOT (linked: a lea) and then took a register, or a stack slot, all through the function.
 *  3. vm_read*z / vm_write*z (for the optional tools/ea64_patch.py, nothing else calls them) and the
 *     stack accesses: the 64-bit address as it is, so rA + d is the host's addressing mode and no instruction of its own. */
#ifndef PPU_VM_NEAR
#  ifdef PPU_VM_BARE
#    define PPU_VM_NEAR 1
#  else
#    define PPU_VM_NEAR 0
#  endif
#endif
#if PPU_VM_NEAR && !defined(PPU_VM_BARE)
#  error "PPU_VM_NEAR needs PPU_VM_BARE"
#endif
#if PPU_VM_NEAR && defined(__ELF__)
#  define PPU_VM_HIDDEN __attribute__((visibility("hidden")))
#else
#  define PPU_VM_HIDDEN
#endif

#if !defined(__x86_64__)
#  error "ppu_vm_fast.h relies on x86-64 doing an unaligned access as one move; build without PPU_VM_FAST"
#endif

#ifdef __cplusplus
extern "C" {
#endif
extern int           vm_store_inline_ok;
extern int           g_spu_coh_armed;
extern unsigned char g_spu_coh_bitmap[];
extern uint32_t      g_barrier_sync_watch;
extern PPU_VM_HIDDEN const unsigned char* const g_ppu_stk_map;
#if PPU_VM_NEAR
extern PPU_VM_HIDDEN uint8_t* PPU_LEAN_CONST vm_base;
#endif
#ifdef __cplusplus
}
#endif

typedef uint16_t ppu_vm_u16 __attribute__((aligned(1), may_alias));
typedef uint32_t ppu_vm_u32 __attribute__((aligned(1), may_alias));
typedef uint64_t ppu_vm_u64 __attribute__((aligned(1), may_alias));
#define PPU_VM_LD(T, p)    (*(volatile const T*)(p))
#define PPU_VM_ST(T, p, v) (*(volatile T*)(p) = (v))

/* PPU_VM_BARE (v00.95; CMake ASCENSION_PPU_VM_BARE): a guest load is the one MOVBE and nothing else, and a guest store
 * tests the reservation bit only. The access helpers were a third of the lifted code's instructions (five of a 32-bit
 * load's six). What the tests were for:
 *  - below 0x10000: the out-of-line load reads the same byte (after a report); a page never backed is backed by the
 *    fault handler (ps4_vm.c), as for the out-of-line load.
 *  - 0xE0000000 and up, the raw-SPU registers: this game makes no raw SPU. Counted on the console over the boot, the
 *    menus, a load and play: no access below 0x10000 or at 0xE0000000 and up.
 *  - the gcm ref word, whose read asks for the next fence (cellGcm_ref_on_poll): the lifted functions that wait on it
 *    call the out-of-line load by name there (vm_read32_ref: tools/refpoll_patch.py).
 *  - the diagnostics (PPU_RWATCH, PPU_HOTMAP, ...): loads no longer see them in such a build (vm_inl_refresh says so).
 *    A store still does: the map it tests is all ones while one is armed (g_ppu_stk_map, as the stack stores). */
/* ---- loads ---- */
#ifdef PPU_VM_BARE
#define PPU_BARE_LD(N, U, T) PPU_MEM_INL T vm_read##N##_inl(uint64_t a) { return __builtin_bswap##N(PPU_VM_LD(U, vm_base + (uint32_t)a)); }
PPU_MEM_INL uint8_t vm_read8_inl(uint64_t a) { return PPU_VM_LD(uint8_t, vm_base + (uint32_t)a); }
PPU_BARE_LD(16, ppu_vm_u16, uint16_t)
PPU_BARE_LD(32, ppu_vm_u32, uint32_t)
PPU_BARE_LD(64, ppu_vm_u64, uint64_t)
static inline uint32_t vm_read32_ref(uint64_t a) { return vm_read32(a); }   /* before the macro: the out-of-line one */
#if PPU_VM_NEAR
#define PPU_NEAR_LD(N, U, T) PPU_MEM_INL T vm_read##N##z_inl(uint64_t a) { return __builtin_bswap##N(PPU_VM_LD(U, vm_base + a)); }
PPU_MEM_INL uint8_t vm_read8z_inl(uint64_t a) { return PPU_VM_LD(uint8_t, vm_base + a); }
PPU_NEAR_LD(16, ppu_vm_u16, uint16_t)
PPU_NEAR_LD(32, ppu_vm_u32, uint32_t)
PPU_NEAR_LD(64, ppu_vm_u64, uint64_t)
#undef PPU_NEAR_LD
#endif
#else
PPU_MEM_INL int vm_inl_ok(uint32_t ea, uint32_t n)
{
    (void)n;
    return __builtin_expect((uint32_t)(ea - 0x10000u) < vm_inl_span, 1);
}
PPU_MEM_INL uint8_t vm_read8_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_inl_ok(ea, 1)) return PPU_VM_LD(uint8_t, PPU_VB + ea);
    return vm_read8(a);
}
PPU_MEM_INL uint16_t vm_read16_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_inl_ok(ea, 2)) return __builtin_bswap16(PPU_VM_LD(ppu_vm_u16, PPU_VB + ea));
    return vm_read16(a);
}
PPU_MEM_INL uint32_t vm_read32_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (__builtin_expect(!vm_inl_ok(ea, 4), 0)) return vm_read32(a);
    if (__builtin_expect(ea == vm_inl_hle, 0)) {
        /* A block of its own (the empty asm keeps it from being merged with the one above): the two tests then
         * stay two compare-and-branch pairs instead of being folded into setcc/setcc/or and one branch. */
        __asm__ volatile("");
        return vm_read32(a);
    }
    return __builtin_bswap32(PPU_VM_LD(ppu_vm_u32, PPU_VB + ea));
}
PPU_MEM_INL uint64_t vm_read64_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_inl_ok(ea, 8)) return __builtin_bswap64(PPU_VM_LD(ppu_vm_u64, PPU_VB + ea));
    return vm_read64(a);
}
#define vm_read32_ref(a) vm_read32_inl(a)
#endif
#define vm_read8(a)  vm_read8_inl(a)
#define vm_read16(a) vm_read16_inl(a)
#define vm_read32(a) vm_read32_inl(a)
#define vm_read64(a) vm_read64_inl(a)
#if PPU_VM_NEAR
#define vm_read8z(a)  vm_read8z_inl(a)
#define vm_read16z(a) vm_read16z_inl(a)
#define vm_read32z(a) vm_read32z_inl(a)
#define vm_read64z(a) vm_read64z_inl(a)
#else
#define vm_read8z(a)  vm_read8_inl(a)
#define vm_read16z(a) vm_read16_inl(a)
#define vm_read32z(a) vm_read32_inl(a)
#define vm_read64z(a) vm_read64_inl(a)
#endif

/* ---- the reservation bitmap ---- */
/* Is a line an n-byte access at ea touches (128-byte lines; the second only when the access crosses into it)
 * marked in `map` (one bit per line, 4-byte aligned, at least 4 MiB)? */
#if PPU_VM_NEAR
/* ea: an address of the guest (below 4 GB), 64 bits wide so that a vm_*z access needs no wrap here either.
 * The odd shapes keep the control flow what it was before the optimizer sees a profile: `any` is used twice, or the
 * branch would be turned round (InstCombine: != 0 becomes == 0 with the targets swapped); `fixed` is compared, not
 * and-ed, or it would become a select; and it is no initialiser, which would be evaluated as a constant: always 0. */
PPU_MEM_INL uint32_t vm_near_hit(const unsigned char* map, uint64_t ea, uint32_t n)
{
    uint16_t w16; memcpy(&w16, map + (ea >> 10), 2);
    const uint32_t near = w16, l0 = (uint32_t)(ea >> 7);
    uint32_t fixed;
    fixed = (uint32_t)__builtin_constant_p(((uint32_t)ea & 127u) > 128u - n);
    const int any = near > 0u - fixed;
    uint32_t hit = (uint32_t)any;
    if (__builtin_expect(any, 0)) {
        const uint32_t l1 = (((uint32_t)ea + n - 1u) >> 7) & 0x1FFFFFFu;
        hit = near >> (l0 & 7) | (uint32_t)map[l1 >> 3] >> (l1 & 7);
    }
    return (hit | (uint32_t)((near >> (l0 & 7) & 1u) > (fixed ^ 1u))) & 1u;
}
#endif
PPU_MEM_INL uint32_t vm_coh_hit(const unsigned char* map, uint32_t ea, uint32_t n)
{
#if PPU_VM_NEAR
    if (n > 1) return vm_near_hit(map, ea, n);
#endif
    uint32_t w;
    memcpy(&w, map + ((ea >> 12) << 2), 4);   /* lines 32k .. 32k+31; line l is bit l & 31 */
    uint32_t hit = w >> ((ea >> 7) & 31u);
    if (n > 1 && __builtin_expect((ea & 127u) > 128u - n, 0)) {
        const uint32_t l1 = ((ea >> 7) + 1u) & 0x1FFFFFFu;
        hit |= (uint32_t)map[l1 >> 3] >> (l1 & 7);
    }
    return hit & 1u;
}

/* ---- stores ---- */
PPU_MEM_INL int vm_st_inl_ok(uint32_t ea, uint32_t n)
{
#ifdef PPU_VM_BARE
    return !vm_coh_hit(g_ppu_stk_map, ea, n);
#endif
    return __builtin_expect((uint32_t)(ea - 0x10000u) < vm_st_span, 1) && !vm_coh_hit(g_spu_coh_bitmap, ea, n);
}
static inline void vm_write8_inl(uint64_t a, uint8_t v)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_st_inl_ok(ea, 1)) { PPU_VM_ST(uint8_t, PPU_VB + ea, v); return; }
    vm_write8(a, v);
}
static inline void vm_write16_inl(uint64_t a, uint16_t v)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_st_inl_ok(ea, 2)) { PPU_VM_ST(ppu_vm_u16, PPU_VB + ea, __builtin_bswap16(v)); return; }
    vm_write16(a, v);
}
static inline void vm_write32_inl(uint64_t a, uint32_t v)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_st_inl_ok(ea, 4)) { PPU_VM_ST(ppu_vm_u32, PPU_VB + ea, __builtin_bswap32(v)); return; }
    vm_write32(a, v);
}
static inline void vm_write64_inl(uint64_t a, uint64_t v)
{
    const uint32_t ea = (uint32_t)a;
    PPU_VB_DECL
    if (vm_st_inl_ok(ea, 8)) { PPU_VM_ST(ppu_vm_u64, PPU_VB + ea, __builtin_bswap64(v)); return; }
    vm_write64(a, v);
}
#if PPU_VM_NEAR
static inline void vm_write8z_inl(uint64_t a, uint8_t v)
{
    if (!vm_coh_hit(g_ppu_stk_map, (uint32_t)a, 1)) { PPU_VM_ST(uint8_t, vm_base + a, v); return; }
    vm_write8(a, v);
}
static inline void vm_write16z_inl(uint64_t a, uint16_t v)
{
    if (!vm_near_hit(g_ppu_stk_map, a, 2)) { PPU_VM_ST(ppu_vm_u16, vm_base + a, __builtin_bswap16(v)); return; }
    vm_write16(a, v);
}
static inline void vm_write32z_inl(uint64_t a, uint32_t v)
{
    if (!vm_near_hit(g_ppu_stk_map, a, 4)) { PPU_VM_ST(ppu_vm_u32, vm_base + a, __builtin_bswap32(v)); return; }
    vm_write32(a, v);
}
static inline void vm_write64z_inl(uint64_t a, uint64_t v)
{
    if (!vm_near_hit(g_ppu_stk_map, a, 8)) { PPU_VM_ST(ppu_vm_u64, vm_base + a, __builtin_bswap64(v)); return; }
    vm_write64(a, v);
}
#define vm_write8z(a, v)  vm_write8z_inl(a, v)
#define vm_write16z(a, v) vm_write16z_inl(a, v)
#define vm_write32z(a, v) vm_write32z_inl(a, v)
#define vm_write64z(a, v) vm_write64z_inl(a, v)
#else
#define vm_write8z(a, v)  vm_write8_inl(a, v)
#define vm_write16z(a, v) vm_write16_inl(a, v)
#define vm_write32z(a, v) vm_write32_inl(a, v)
#define vm_write64z(a, v) vm_write64_inl(a, v)
#endif
#define vm_write8(a, v)  vm_write8_inl(a, v)
#define vm_write16(a, v) vm_write16_inl(a, v)
#define vm_write32(a, v) vm_write32_inl(a, v)
#define vm_write64(a, v) vm_write64_inl(a, v)

/* ---- lvx / stvx (vm_raw_ld16 / vm_raw_st16 above, by name: the lifter masks ea to the quadword) ---- */
/* Two doubleword moves each way, as before (each single-copy atomic when aligned), without the aligned/memcpy
 * split. The store's gate: the store span and the reservation bitmap, where it was the SPU_WTRACE window (re-read
 * after every store) and g_spu_coh_armed (likewise) before. vm_st_raw_slow (ppu_loader.cpp) is a plain store
 * where no line is reserved and no trace is armed, so a store it now gets because the span is 0 (a write
 * diagnostic: they never looked at vector stores) or ea is outside the span writes the same bytes; SPU_WTRACE
 * armed sets the span to 0, so traced stores reach the trace as before. g_spu_coh_armed is dropped as the scalar
 * stores dropped it: it only says whether any bit is set yet, and the bit is set before the flag. */
PPU_MEM_INL void vm_raw_ld16_fast(void* dst, uint64_t ea)
{
    uint64_t lo = PPU_VM_LD(ppu_vm_u64, vm_base + (uint32_t)ea), hi = PPU_VM_LD(ppu_vm_u64, vm_base + (uint32_t)(ea + 8));
    memcpy(dst, &lo, 8); memcpy((uint8_t*)dst + 8, &hi, 8);
}
PPU_MEM_INL void vm_raw_st16_fast(uint64_t ea, const void* src)
{
    const uint32_t e = (uint32_t)ea;
    if (vm_st_inl_ok(e, 16) && !(e & 7u)) {
        uint64_t lo, hi; memcpy(&lo, src, 8); memcpy(&hi, (const uint8_t*)src + 8, 8);
        PPU_VM_ST(ppu_vm_u64, vm_base + e, lo);
        PPU_VM_ST(ppu_vm_u64, vm_base + e + 8, hi);
    } else vm_st_raw_slow(e, src, 16);
}
#define vm_raw_ld16(dst, ea) vm_raw_ld16_fast(dst, ea)
#define vm_raw_st16(ea, src) vm_raw_st16_fast(ea, src)

/* ---- guest-stack stores (ppu_lifter.py --lean-stores: r1 + displacement; see ppu_recomp.h) ---- */
#if PPU_VM_NEAR
typedef uint64_t ppu_stk_ea;   /* r1 + displacement needs no wrap: r1 is loaded, moved and added to only, and the host sets it from 32 bits */
#define PPU_STK_HIT(map, a, n) ((n) > 1 ? vm_near_hit(map, a, n) : vm_coh_hit(map, (uint32_t)(a), n))
#else
typedef uint32_t ppu_stk_ea;
#define PPU_STK_HIT(map, a, n) vm_coh_hit(map, (uint32_t)(a), n)
#endif
PPU_MEM_INL void vm_stk_put8(uint8_t* b, ppu_stk_ea ea, uint8_t v)   { PPU_VM_ST(uint8_t, b + ea, v); }
PPU_MEM_INL void vm_stk_put16(uint8_t* b, ppu_stk_ea ea, uint16_t v) { PPU_VM_ST(ppu_vm_u16, b + ea, __builtin_bswap16(v)); }
PPU_MEM_INL void vm_stk_put32(uint8_t* b, ppu_stk_ea ea, uint32_t v) { PPU_VM_ST(ppu_vm_u32, b + ea, __builtin_bswap32(v)); }
PPU_MEM_INL void vm_stk_put64(uint8_t* b, ppu_stk_ea ea, uint64_t v) { PPU_VM_ST(ppu_vm_u64, b + ea, __builtin_bswap64(v)); }
#define PPU_STK_ONE(N, T) \
PPU_MEM_INL void vm_stk_write##N(uint64_t a, T v) \
{ uint8_t* const b = vm_base; const unsigned char* const map = g_ppu_stk_map; \
  if (__builtin_expect(!PPU_STK_HIT(map, a, N / 8), 1)) vm_stk_put##N(b, (ppu_stk_ea)a, v); \
  else (vm_write##N)(a, v); } \
PPU_MEM_INL void vm_stk_write##N##g(int ok, uint64_t a, T v) \
{ uint8_t* const b = vm_base; \
  if (__builtin_expect(ok, 1)) vm_stk_put##N(b, (ppu_stk_ea)a, v); else (vm_write##N)(a, v); }
PPU_STK_ONE(8, uint8_t)
PPU_STK_ONE(16, uint16_t)
PPU_STK_ONE(32, uint32_t)
PPU_STK_ONE(64, uint64_t)
#undef PPU_STK_ONE
/* len <= 2048 (the lifter caps a run there): at most 17 lines, so the bits fit the 32-bit word read at the first
 * line's byte, and below 0xFFFF0000 the run neither wraps nor reads past the 4 MiB map. (Unchanged.) */
PPU_MEM_INL int vm_stk_run_ok(uint64_t a, uint32_t len)
{
    const unsigned char* const map = g_ppu_stk_map;
#if PPU_VM_NEAR
    uint32_t near = 0;
    memcpy(&near, map + (a >> 10), len <= 1024u ? 2 : 4);
    if (__builtin_expect(near == 0, 1)) { __asm__ volatile(""); return 1; }   /* the asm: a block, as below */
    return 0;
#endif
    const uint32_t ea = (uint32_t)a;
    if (!__builtin_expect(ea < 0xFFFF0000u, 1)) return 0;
    const uint32_t l0 = ea >> 7, l1 = (ea + len - 1u) >> 7;
    uint32_t w; memcpy(&w, map + (l0 >> 3), 4);   /* little-endian: line l0 + j is bit (l0 & 7) + j */
    return !((w >> (l0 & 7)) & ((2u << (l1 - l0)) - 1u));
}

#include "ppu_icall_inline.h"   /* PPU_ICALL_INLINE: the lifted code's indirect calls at their sites */
