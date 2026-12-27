/* rsx_tex_swatch.h on the PC: 1. a hash made in parts is the whole one; 2. writer threads against the checks, held textures and
 * the background reads: every texture must show its memory once the writers rest, and a frame must not read more than its budget;
 * 3. a write that reports nothing is found by the audit; 4. gcm_copy_block_nt. Built by run_tex_swatch.sh (hash.inc, copy.inc cut out of the sources). */
#define _GNU_SOURCE
#include <immintrin.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
uint8_t* vm_base; int g_ld_prefetch = 1; static u32 g_ld_frames = 1000; volatile long long g_ld_tex_hash_skipped, g_ld_tex_hash_done;
unsigned char g_spu_coh_bitmap[(1u << 22) + 64]; int g_spu_coh_armed; volatile uint32_t g_tsw_resv; volatile unsigned long long g_tsw_cleared;
unsigned long long ps3_qpc_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ull + t.tv_nsec / 1000; }
#define IsProcessorFeaturePresent(x) 1
#define YieldProcessor() _mm_pause()
typedef struct { u32 location, offset, format, width, height, span; } rsx_dsp_texture;
typedef struct { u32 location, offset, format, width, height; void* tex; u64 content_hash; u32 last_hash_frame, sw_ok, sw_sum, sw_frame, sw_held, sw_queued;
                 u8* shown; u32 span; } texcache_t;
static struct { texcache_t textures[64]; u32 n_textures; } g;
static u32 texture_source_span(const rsx_dsp_texture* t) { return t->span; }
static const u8* guest_ptr(u32 l, u32 o, u32 n) { (void)l; (void)n; return vm_base + 0xC0000000u + o; }
#include "hash.inc"
#include "rsx_tex_swatch.h"
#include "copy.inc"
/* spu_coherency.c's side */
static void notify(u32 ea) { u64* w = (u64*)(void*)&g_spu_coh_bitmap[(ea >> 13) << 3];
    if (__atomic_load_n(w, __ATOMIC_RELAXED)) { __atomic_exchange_n(w, 0ull, __ATOMIC_SEQ_CST); __atomic_fetch_add(&g_tsw_cleared, 1, __ATOMIC_RELAXED); } }
static int marked(u32 ea) { return g_spu_coh_armed && (__atomic_load_n(&g_spu_coh_bitmap[ea >> 10], __ATOMIC_RELAXED) >> ((ea >> 7) & 7)) & 1; }
#define N 24
static rsx_dsp_texture T[N]; static volatile int stop, silent; static long long hashed, decoded;
static u64 rnd(u64* s) { *s ^= *s << 13; *s ^= *s >> 7; *s ^= *s << 17; return *s; }
static void* writer(void* a) {
    u64 s = 77 + (uintptr_t)a * 991;
    while (!stop) {
        const rsx_dsp_texture* t = &T[rnd(&s) % N]; const u32 burst = 1 + rnd(&s) % 400;
        for (u32 k = 0; k < burst; k++) { const u32 ea = 0xC0000000u + t->offset + (u32)(rnd(&s) % (t->span - 8) & ~7ull); const int m = marked(ea);
            __atomic_store_n((u64*)(void*)(vm_base + ea), rnd(&s), __ATOMIC_RELAXED); if (m) notify(ea); }   /* a guest store: test, store, report */
        if (rnd(&s) % 4 == 0) usleep(rnd(&s) % 30000); }
    return NULL; }
static void bind(u32 i) {   /* texture_srv_slot, what matters of it; no dynamic_frame: harder than the real one */
    texcache_t* e = &g.textures[i]; const rsx_dsp_texture* t = &T[i]; const u8* src = guest_ptr(0, t->offset, t->span);
    if (!e->tex) { memset(e, 0, offsetof(texcache_t, shown)); e->offset = t->offset; ld_tsw_new(t, e); e->content_hash = ld_th2_hash(src, t->span); memcpy(e->shown, src, t->span); e->tex = e; e->last_hash_frame = g_ld_frames; return; }
    if (e->last_hash_frame == g_ld_frames) return;
    u32 sum = 0, sw = ld_tsw_check(e, t, i, 1, &sum);
    if (e->last_hash_frame == g_ld_frames) return;
    const u64 h = ld_th2_hash(src, t->span); hashed += t->span;
    if (sw) sw = ld_tsw_hashed(e, t, sw, 1, 1, h);
    if (h != e->content_hash) { memcpy(e->shown, src, t->span); e->content_hash = h; decoded++; }
    e->last_hash_frame = g_ld_frames; e->sw_ok = (sw & TSW_TRUST) != 0; e->sw_held = sw != 0; e->sw_sum = sum; e->sw_frame = g_ld_frames; }
static void frame(u32 us) { g_ld_frames++; const long long b = s_tswc.readb; ld_tsr_frame(); if (s_tswc.readb - b > ((long long)g_ld_tex_read_kb << 10)) { puts("BUDGET"); exit(1); }
    for (u32 i = 0; i < N; i++) bind(i);
    usleep(us); }
static int wrong(void) { int w = 0; for (u32 i = 0; i < N; i++) w += memcmp(g.textures[i].shown, guest_ptr(0, T[i].offset, T[i].span), T[i].span) != 0; return w; }
int main(int argc, char** argv) {
    const int secs = argc > 1 ? atoi(argv[1]) : 10; u64 s = argc > 2 ? strtoull(argv[2], 0, 0) | 1 : 12345;
    vm_base = mmap(NULL, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); setenv("LD_TEX_SWATCH_STATS", "1", 1); setenv("LD_TEX_READ_KB", "256", 1);
    ld_tex_hash2(); ld_tsw_mode();
    { u8* m = vm_base + 0xC8000000u; for (u32 i = 0; i < 1u << 20; i += 8) *(u64*)(m + i) = rnd(&s); long n = 0;
      for (int k = 0; k < 30000; k++) { const u32 o = rnd(&s) % 4096, sp = 1 + rnd(&s) % (k % 8 ? 3000 : 300000); u64 lane[16]; memcpy(lane, ld_th2_seed, sizeof lane); const u32 wh = sp & ~127u;
        for (u32 at = 0; at < wh;) { u32 p = (1 + rnd(&s) % 64) * 128; if (p > wh - at) p = wh - at; ld_th2_part(lane, m + o + at, p); at += p; }
        const u64 a = ld_th2_end(lane, m + o, wh, sp); if (a != ld_th2_hash(m + o, sp) || a != ld_th2_hash_scalar(m + o, sp)) { puts("HASH DIFFERS"); return 1; } n++; }
      printf("1. %ld hashes in parts: the same\n", n);
      u8* d = vm_base + 0xCA000000u; for (int k = 0; k < 6000; k++) { const u32 so = rnd(&s) % 300, dp = rnd(&s) % 300, len = 256 + rnd(&s) % (k % 8 ? 9000 : 700000); memset(d, 0xEE, dp); memset(d + dp + len, 0xEE, 200);
        gcm_copy_block_nt(d + dp, m + so, len, 2 + k % 4); int bad = memcmp(d + dp, m + so, len) != 0; for (u32 q = 0; q < dp; q++) bad |= d[q] != 0xEE; for (u32 q = 0; q < 200; q++) bad |= d[dp + len + q] != 0xEE;
        if (bad) { puts("COPY DIFFERS"); return 1; } }
      puts("4. 6000 block copies: right, nothing outside"); }
    u32 at = 0x1000; g.n_textures = N;   /* neighbours share blocks */
    for (u32 i = 0; i < N; i++) { T[i] = (rsx_dsp_texture){ 0, at, 0x88, 512, 512, (u32)(4096 + rnd(&s) % 700000) & ~15u }; at += T[i].span + (i & 1 ? 0 : 128); g.textures[i].shown = malloc(T[i].span); }
    int rounds = 0, bad = 0; const unsigned long long t0 = ps3_qpc_us();
    while (ps3_qpc_us() - t0 < secs * 1000000ull) {
        stop = 0; pthread_t th[4]; for (uintptr_t k = 0; k < 4; k++) pthread_create(&th[k], 0, writer, (void*)(k + rounds * 4));
        for (int f = 0; f < 60; f++) frame(1000);
        stop = 1; for (int k = 0; k < 4; k++) pthread_join(th[k], 0);
        frame(100); frame(100); const int w = wrong(); if (w) { bad++; for (int f = 0; f < 900 && wrong(); f++) frame(1000); if (wrong()) { puts("STAYS WRONG"); return 1; } }
        for (int f = 0; f < 220; f++) frame(1000);
        rounds++; }
    printf("2. %d rounds: %d not right two frames after the last write (healed later); decoded %lld, hashed %lld MB, held %lld, read %lld MB, proved %lld, audited %lld, dropped %lld, missed %lld, late %lld\n",
           rounds, bad, decoded, hashed >> 20, s_tswc.held, s_tswc.readb >> 20, s_tswc.proved, s_tswc.reread, s_tswc.dropped, s_tswc.missed, s_tswc.late);
    for (int f = 0; f < 700; f++) frame(300);
    if (s_tswc.missed != 0) puts("(a store between test and mark was seen as missed)");
    const long long h0 = hashed, m0 = s_tswc.missed; for (int f = 0; f < 400; f++) frame(100); printf("   at rest: %lld KB hashed at binds in 400 frames\n", (hashed - h0) >> 10);
    vm_base[0xC0000000u + T[5].offset + 777] ^= 1; int f = 0; while (wrong() && f < 5000) { frame(300); f++; }
    printf("3. a silent write: found after %d frames, missed %lld\n", f, s_tswc.missed - m0); return wrong() || !(s_tswc.missed - m0); }
