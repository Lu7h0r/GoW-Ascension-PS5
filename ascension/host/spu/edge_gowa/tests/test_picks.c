/* test_picks.c (v01.04): which lifted program the SPU runtime picks for streamed vertex programs, through the real spu_channels.c, for all
 * the registered ones: (A) a GET from the program's own address; (B) the program somewhere in a block from the heap (the scan by content);
 * (C) no GET seen: spu_lifted_probe on its bytes. The pick must be the program itself (or one whose bytes there are identical). */
#include "spu_helpers.h"
#include "spu_interp.h"
#include "spu_dma.h"
#include <stdio.h>
#include <stdlib.h>
#include "edge_rt_host.h"
int edge_gpu_nt_9080(spu_context* c) { (void)c; return 0; } int edge_gpu_nt_51d0(spu_context* c) { (void)c; return 0; }
typedef struct { uint32_t ea, span, own, img; } frag;
static const frag F[] = {
#include "frags.inc"
};
#define NF ((int)(sizeof F / sizeof *F))
static uint64_t S = 88172645463325252ull; static uint64_t R(void) { S ^= S << 13; S ^= S >> 7; S ^= S << 17; return S; }
static int at(const spu_context* c, uint32_t lsa) { int best = 0; for (int s = 0; s < SPU_RESIDENT_CODE_SLOTS; s++) if (c->resident_code[s].image_id && c->resident_code[s].lsa == lsa) best = c->resident_code[s].image_id; return best; }
static const frag* by_img(int i) { for (int k = 0; k < NF; k++) if ((int)F[k].img == i) return &F[k]; return 0; }
static int right(const frag* f, int img) { if (img == (int)f->img) return 1; const frag* g = by_img(img); return g && !memcmp(vm_base + g->ea, vm_base + f->ea, f->own); }
int main(int ac, char** av)
{
    rt_memory(av[1]); rt_images(); spu_context* c = rt_new(); int bad[3] = {0}, n[3] = {0}, skip = 0;
    const int rounds = ac > 2 ? atoi(av[2]) : 40;
    for (int k = 0; k < NF; k++) for (int t = 0; t < rounds; t++) for (int m = 0; m < 3; m++) {
        const frag* f = &F[k]; if (f->own > 0x8000) { skip++; continue; }
        spu_mfc_release(c); memset(c->resident_code, 0, sizeof c->resident_code); memset(c, 0, sizeof *c); spu_context_init(c, 0); c->image_id = 5; c->policy_mode = 1; c->status = SPU_STATUS_RUNNING;
        for (uint32_t i = 0; i < SPU_LS_SIZE; i += 8) { uint64_t v = R(); memcpy(c->ls + i, &v, 8); }
        const uint32_t L = 0x11000 + (uint32_t)(R() % 0x1000) * 16, len = m == 0 ? f->span : f->own; memcpy(c->ls + L, vm_base + f->ea, len);
        if (m == 0) spu_overlay_note_get(c, f->ea, c->ls + L, f->span);
        else if (m == 1) { const uint32_t pre = (uint32_t)(R() % 40) * 16, sz = pre + len + (uint32_t)(R() % 40) * 16; spu_overlay_note_get(c, 0x40001000u, c->ls + L - pre, sz < 0x200 ? 0x200 : sz); }
        else spu_lifted_probe(c, L);
        const int img = at(c, L); n[m]++;
        if (!right(f, img)) { const frag* g = by_img(img); if (bad[m]++ < 12) printf("  %c: %06X (image %u) picked image %d (%06X)\n", 'A' + m, f->ea, f->img, img, g ? g->ea : 0); }
    }
    printf("picks: own address %d, %d wrong | in a heap block %d, %d wrong | by its bytes %d, %d wrong | left out %d\n", n[0], bad[0], n[1], bad[1], n[2], bad[2], skip);
    return bad[0] + bad[1] + bad[2] != 0;
}
