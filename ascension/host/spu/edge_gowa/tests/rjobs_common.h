/* What the lifted functions give back: t_clob counts returns with one of the caller's registers 80 to 127 changed (the run
 * wrote over a frame's saves: a count or a pointer went wild; the native has no such saves). For a source with
 * RJ_SNAP(ctx, <address>) at every function's start; t_isfn: the block's functions. After spu_context.h, before rj_mfc.h. */
#ifdef RJ_SHADOW
static uint8_t t_isfn[0x10000]; static long t_clob, t_odd;   /* t_odd: calls through the pointer at 0x14F5C that went elsewhere than to 0x52C8 */ static int t_shn, t_shon; static struct { uint32_t lr, sp; u128 g[48]; } t_sh[64];
static void rj_shadow_in(spu_context* c, uint32_t e)
{ if (t_shon && e != 0x52C8 && (c->gpr[0]._u32[0] & 0x3FFFC) == 0x14F60 && (t_shn == 0 || t_sh[t_shn - 1].lr != 0x14F60)) t_odd++;
  if (t_shon && t_isfn[e >> 2 & 0xFFFF] && t_shn < 64) { t_sh[t_shn].lr = c->gpr[0]._u32[0] & 0x3FFFC; t_sh[t_shn].sp = c->gpr[1]._u32[0]; memcpy(t_sh[t_shn++].g, &c->gpr[80], sizeof t_sh[0].g); } }
static void rj_shadow_out(spu_context* c)
{ while (t_shon && t_shn && t_sh[t_shn - 1].lr == ((uint32_t)c->pc & 0x3FFFC) && t_sh[t_shn - 1].sp == c->gpr[1]._u32[0]) t_clob += memcmp(t_sh[--t_shn].g, &c->gpr[80], sizeof t_sh[0].g) != 0; }
#undef SPU_RET      /* spu_context.h's, with the check */
#define SPU_RET(ctx) do { (ctx)->pc = (ctx)->gpr[0]._u32[0]; rj_shadow_out(ctx); if ((ctx)->host_depth == 0) g_spu_trampoline_fn = spu_indirect_branch; return; } while (0)
#else
/* The captured states of RenderJobs for test_rjobs*.c: cap_<id>.bin, records of registers + local store. */
#include <unistd.h>
static const struct { int id; uint32_t entry; } s_ids[] = { { 1, 0xB0F0 }, { 2, 0xB010 }, { 3, 0x6A48 }, { 4, 0x6A08 }, { 5, 0x12CE8 }, { 7, 0x117C8 }, { 8, 0x11748 }, { 9, 0x11E64 }, { 10, 0x11E68 },
    { 11, 0x139B0 }, { 12, 0x8A04 }, { 13, 0xA104 }, { 14, 0xAB4C }, { 16, 0x125A0 }, { 18, 0x8D6C }, { 19, 0x8D40 }, { 20, 0x8E30 }, { 21, 0x14DEC }, { 22, 0x14DA4 }, { 23, 0x14DE4 }, { 24, 0xDA00 }, { 25, 0x123D0 },
    { 26, 0x12380 }, { 27, 0x9D40 }, { 28, 0x9D00 }, { 29, 0x8398 }, { 30, 0x8338 }, { 31, 0x15908 }, { 32, 0x15670 }, { 33, 0x158A8 }, { 34, 0x159B8 } };
enum { NID = sizeof s_ids / sizeof s_ids[0] };
static const uint8_t* s_don[1000]; static uint32_t s_done[1000]; static long s_ndon, s_nstart; static uint8_t* s_start;   /* local stores (registers before them) */
static int s_pmn;
/* the job manager's policy module below 0x4000: 0x17B8 gives a DMA tag */
static void rj_pm(spu_context* c)
{
#ifdef RGN_TEST
  if ((c->gpr[0]._u32[0] & 0x3FFFC) == 0x14F60) t_odd++;
#endif
  if ((c->pc & SPU_LS_MASK) == 0x17B8) c->gpr[3] = spu_make_preferred_u32((0x1F - s_pmn++) & 31); c->pc = c->gpr[0]._u32[0] & SPU_LS_MASK; g_spu_trampoline_fn = spu_indirect_branch; }
static void rjobs_open(const char* dir)
{
    for (int k = 0; k < NID; k++) {
        char p[400]; snprintf(p, sizeof p, "%s/cap_%d.bin", dir, s_ids[k].id); rj_open(p);
        for (long i = 0; i < s_n && s_ndon < 1000; i++) { s_done[s_ndon] = s_ids[k].entry; s_don[s_ndon++] = s_st + i * RJ_REC + 2048; }
        if (s_ids[k].id == 21) { s_start = s_st; s_nstart = s_n; }
    }
    rj_find(0x4000); for (int k = 0; k < 0x1000; k++) s_tab[k] = rj_pm;
}
static void rjobs_load(spu_context* c, long i) { memcpy(c->gpr, s_start + i * RJ_REC, 2048); memcpy(c->ls, s_start + i * RJ_REC + 2048, SPU_LS_SIZE); }
static void rjobs_reset(void) { rj_decs = rj_muts = rj_polls = 0; s_pmn = 0; }
/* 1: this file's two hooks off, by the switch's bits (GOWA_EDGE_OFF=RJ/C228,RJ/14DEC): with g_edge_mode 1 the module runs as
 * it did before them, with the natives RJ/6D90 and RJ/6CF0. The times are against that */
static int hook_id(const char* name);   /* rj11_common.h */
static void rjobs_was(int off)
{
    static int id[2] = { -1 }; if (id[0] < 0) id[0] = hook_id("RJ/C228"), id[1] = hook_id("RJ/14DEC");
    for (int i = 0; i < 2; i++) { const uint64_t m = 1ull << (id[i] & 63); if (off) g_edge_off[id[i] >> 6] |= m; else g_edge_off[id[i] >> 6] &= ~m; }
}
#endif
