/* PPU_ICALL_INLINE (CMake ASCENSION_PPU_ICALL_INLINE): a lifted function's indirect calls (bctrl, bctr, blrl), each
 * with a table probe and a host call of its own.
 *
 * All of the lift's call sites (8,300) went through the one indirect jump inside ps3_indirect_call (ppu_loader.cpp):
 * the processor predicts an indirect jump by where it stands and by the way to it, and PGO saw one site with every
 * target of the game. Here a site calls its own target: a processor has one jump to predict that nearly always goes
 * to the same place, and PGO's value profile is the site's own, so that clang can make a direct call of it, or put a
 * small target of the same file in line.
 *
 * The lifted sources keep their text, "ps3_indirect_call(ctx);": the name is a macro for the function below, and the
 * declaration that each of them has declares that one once more. The runtime's own files do not see this header.
 *
 * What a call here does: the probe (PPU_ICALL_TAB's table), the call, the pending cross-fragment tail call. What
 * ps3_indirect_call does besides, and why nothing needs it for a call that the table has:
 *   - g_active_ctx = ctx: it is set where a thread, a callback or the program starts to run guest code with a ctx
 *     (ppu_thread_entry_trampoline, ppu_guest_call*, ppu_run) and put back after a callback; between these there is one
 *     ctx a thread, so the store writes what is there.
 *   - the depth count: its one reader is the recursion cap (over 4,000 nested calls the call is skipped).
 *     ps3_indirect_call keeps counting its own; a runaway recursion through the table now ends as a stack overflow.
 *   - the stack of targets (vcall_stk): nothing reads it.
 * An entry exists only while none of the diagnostics is on that the dispatcher's full path has (icall_fast_decide), so
 * with one of them, with PPU_ICALL_TAB=0 and with the lab's "icall 0" every call goes to ps3_indirect_call, as before. */
#ifndef PPU_ICALL_INLINE_H
#define PPU_ICALL_INLINE_H
#if defined(PPU_ICALL_INLINE) && PPU_ICALL_INLINE
#  if !(defined(PPU_TRAMP_CTX) && PPU_TRAMP_CTX) || !(defined(PPU_DISPATCH_TLS1) && PPU_DISPATCH_TLS1)
#    error "PPU_ICALL_INLINE needs PPU_TRAMP_CTX and PPU_DISPATCH_TLS1 (the dispatcher's table and a tail call in ctx)"
#  endif
#  define PPU_ICALL_TAB_MASK 0xFFFFu   /* ppu_loader.cpp's PPU_ICALL_TAB_BITS */
extern "C" {
/* By guest address: the address below, the host function above as its distance from the table; 0: not there. */
extern uint64_t g_ppu_icall_tab[] __attribute__((visibility("hidden")));
void ps3_indirect_call(ppu_context* ctx);
__attribute__((noinline, cold)) void ppu_icall_drain(ppu_context* ctx);
static inline __attribute__((always_inline)) void ppu_icall_at_site(ppu_context* ctx)
{
    const uint32_t addr = (uint32_t)ctx->ctr;
    const int64_t ent = (int64_t)__atomic_load_n(&g_ppu_icall_tab[(addr >> 2) & PPU_ICALL_TAB_MASK], __ATOMIC_RELAXED);
    if (__builtin_expect((uint32_t)ent == addr && (ent >> 32) != 0, 1)) {
        ((void (*)(ppu_context*))((uintptr_t)g_ppu_icall_tab + (uintptr_t)(ent >> 32)))(ctx);
        if (__builtin_expect(ctx->tramp_fn != 0, 0)) ppu_icall_drain(ctx);
    } else {
        ps3_indirect_call(ctx);
    }
}
}
#  define ps3_indirect_call ppu_icall_at_site
#endif
#endif
