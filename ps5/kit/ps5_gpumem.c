/* ps5_gpumem.c -- the graphics driver's memory calls (radv_ps5_memory_alloc/_free of its PS5 winsys): small blocks out of 2 MB pieces.
 *
 * The driver asks the system for direct memory, a mapping and an address range for every buffer object, and gives all three back when the
 * object goes: 0.03-0.1 ms a call, 16 KB as much as 16 MB. A command list's first use takes three or four such objects (its words, its
 * upload memory, a descriptor pool), and a view seen for the first time parks 270-370 draws in lists of their own for two frames
 * (rsx_live_draw.c, ld_fd_park): 1,800 calls and 92 ms of a 142 ms frame at chapter 20's start (measured, v01.07).
 *
 * PS5_GPU_MEM_SMALL=<KB>: blocks up to this size (default 512; 0: none, every block from the system as the driver does it) are cut in
 * 16 KB steps out of 2 MB pieces, the pieces for the driver's 4 GB window apart from the others. A piece nobody uses any more is kept, up
 * to PS5_GPU_MEM_KEEP=<MB> of them (default 128), and goes back to the system beyond that, or when the system has no memory left.
 * What is in a block is whatever was there, as with memory from the system's pool; the driver clears what it promises to be clear.
 * LD_WALK_SAMPLE (rsx_live_draw.c): every call is a note in its file ('M' made, 'm' given back; how long it took, how much, which thread).
 * PS5_GPU_MEM_STATS=1: a "[gpu-mem]" line every 1024 calls. Linked with --wrap (cmake/ps5.cmake). Test: ps5/tests/test_gpumem.c. */
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

struct radv_ps5_memory { uint8_t* cpu; uint64_t bytes; int64_t physical; uint32_t granule, granules; bool window_replay; };   /* radv_ps5_platform.h */
extern bool __real_radv_ps5_memory_alloc(uint64_t bytes, uint64_t alignment, bool window32, struct radv_ps5_memory* out);
extern void __real_radv_ps5_memory_free(struct radv_ps5_memory* m);
extern unsigned long long ps3_qpc_us(void);
extern volatile int g_ld_ws_on;
extern void ld_ws_note(unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned);

#define PAGE 0x4000ull
#define PIECE 0x200000ull
#define PAGES 128u                          /* of a piece */
#define PIECES 4096u
#define CUT 0x50000000u                     /* granules of a block out of a piece: this | the piece (a real count is far below) */
typedef unsigned __int128 pages_t;
typedef struct { struct radv_ps5_memory m; pages_t free; uint32_t n_free; bool used, window32; } piece_t;
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static piece_t s_p[PIECES];
static unsigned s_top;                      /* no piece at or above it */
static unsigned s_pieces, s_empty, s_keep;  /* pieces held; of those, unused; how many unused ones stay */
static int s_stats, s_ready;
static struct { unsigned long long made, made_us, cut, cut_us, freed, freed_us; } s_st;
volatile int g_ps5_gpu_mem_small_kb = -1;   /* the lab's "sw gpumem" */

static void settle(void)                    /* under the lock */
{
    if (s_ready) return;
    const char* e = getenv("PS5_GPU_MEM_SMALL");
    if (g_ps5_gpu_mem_small_kb < 0) g_ps5_gpu_mem_small_kb = e && *e ? atoi(e) : 512;
    s_keep = (e = getenv("PS5_GPU_MEM_KEEP")) && *e ? (unsigned)atoi(e) / 2u : 64u;
    s_stats = (e = getenv("PS5_GPU_MEM_STATS")) && e[0] == '1';
    s_ready = 1;
}
/* n pages in a row, the first at a multiple of step, in the piece's free ones: the lowest place, or -1 */
static int place(pages_t f, unsigned n, unsigned step)
{
    for (unsigned have = 1; have < n;) { const unsigned k = have < n - have ? have : n - have; f &= f >> k; have += k; }   /* bit i: i..i+n-1 are free */
    for (;;) {
        const uint64_t lo = (uint64_t)f, hi = (uint64_t)(f >> 64);
        if (!lo && !hi) return -1;
        const unsigned at = lo ? (unsigned)__builtin_ctzll(lo) : 64u + (unsigned)__builtin_ctzll(hi);
        if (!(at % step)) return (int)at;
        f &= f - 1;
    }
}
static pages_t mask(unsigned at, unsigned n) { return (n >= PAGES ? ~(pages_t)0 : (((pages_t)1 << n) - 1)) << at; }
static bool cut(unsigned n, unsigned step, bool window32, struct radv_ps5_memory* out)   /* under the lock */
{
    for (unsigned i = 0; i < s_top; i++) {
        piece_t* p = &s_p[i];
        if (!p->used || p->window32 != window32 || p->n_free < n) continue;
        const int at = place(p->free, n, step);
        if (at < 0) continue;
        if (p->n_free == PAGES) s_empty--;
        p->free &= ~mask((unsigned)at, n); p->n_free -= n;
        *out = (struct radv_ps5_memory){ .cpu = p->m.cpu + (uint64_t)at * PAGE, .bytes = n * PAGE, .physical = p->m.physical + (int64_t)((uint64_t)at * PAGE),
                                         .granule = (uint32_t)at, .granules = CUT | i };
        return true;
    }
    return false;
}
static bool add(const struct radv_ps5_memory* m, bool window32)   /* under the lock */
{
    unsigned i = 0;
    while (i < s_top && s_p[i].used) i++;
    if (i == PIECES) return false;
    if (i == s_top) s_top++;
    s_p[i] = (piece_t){ .m = *m, .free = ~(pages_t)0, .n_free = PAGES, .used = true, .window32 = window32 };
    s_pieces++; s_empty++;
    return true;
}
static bool take_empty(struct radv_ps5_memory* m)   /* under the lock: an unused piece leaves; its memory is the caller's to give back */
{
    if (!s_empty) return false;
    for (unsigned i = s_top; i--;)
        if (s_p[i].used && s_p[i].n_free == PAGES) {
            *m = s_p[i].m; s_p[i].used = false; s_pieces--; s_empty--;
            while (s_top && !s_p[s_top - 1].used) s_top--;
            return true;
        }
    return false;
}
static unsigned tid(void) { return (unsigned)((uintptr_t)pthread_self() >> 4); }
static void say(void)                       /* under the lock */
{
    if ((s_st.made + s_st.cut) & 1023u) return;
    fprintf(stderr, "[gpu-mem] from the system %llu in %llu ms, cut from pieces %llu in %llu ms, given back %llu in %llu ms; %u pieces of 2 MB, %u of them unused\n",
            s_st.made, s_st.made_us / 1000, s_st.cut, s_st.cut_us / 1000, s_st.freed, s_st.freed_us / 1000, s_pieces, s_empty);
}

bool __wrap_radv_ps5_memory_alloc(uint64_t bytes, uint64_t alignment, bool window32, struct radv_ps5_memory* out)
{
    const unsigned long long t0 = ps3_qpc_us();
    const uint64_t n = ((bytes ? bytes : 1) + PAGE - 1) / PAGE;
    uint64_t step = 1;
    while (step * PAGE < alignment) step *= 2;
    pthread_mutex_lock(&s_lock);
    settle();
    const bool small = g_ps5_gpu_mem_small_kb > 0 && n * PAGE <= (uint64_t)g_ps5_gpu_mem_small_kb << 10 && n <= PAGES / 2 && step <= PAGES / 2;
    bool ok = small && cut((unsigned)n, (unsigned)step, window32, out), was_cut = ok;
    pthread_mutex_unlock(&s_lock);
    if (small && !ok) {
        struct radv_ps5_memory m;
        if (__real_radv_ps5_memory_alloc(PIECE, PIECE, window32, &m)) {
            pthread_mutex_lock(&s_lock);
            const bool in = add(&m, window32);
            if (in) ok = was_cut = cut((unsigned)n, (unsigned)step, window32, out);   /* (another thread may have been quicker; then the system's) */
            pthread_mutex_unlock(&s_lock);
            if (!in) __real_radv_ps5_memory_free(&m);
        }
    }
    if (!ok) ok = __real_radv_ps5_memory_alloc(bytes, alignment, window32, out);
    if (!ok) {                              /* no memory left: what is unused goes back first */
        for (;;) {
            struct radv_ps5_memory m;
            pthread_mutex_lock(&s_lock);
            const bool any = take_empty(&m);
            pthread_mutex_unlock(&s_lock);
            if (!any) break;
            __real_radv_ps5_memory_free(&m);
        }
        ok = __real_radv_ps5_memory_alloc(bytes, alignment, window32, out);
    }
    const unsigned us = (unsigned)(ps3_qpc_us() - t0);
    if (g_ld_ws_on) ld_ws_note('M', (unsigned)(n * PAGE >> 10), us, (window32 ? 1u : 0u) | (was_cut ? 2u : 0u), tid(), (unsigned)(alignment >> 10), 0, 0);
    if (s_stats) {
        pthread_mutex_lock(&s_lock);
        if (was_cut) { s_st.cut++; s_st.cut_us += us; } else { s_st.made++; s_st.made_us += us; }
        say();
        pthread_mutex_unlock(&s_lock);
    }
    return ok;
}

void __wrap_radv_ps5_memory_free(struct radv_ps5_memory* m)
{
    if (!m->cpu) return;
    const unsigned long long t0 = ps3_qpc_us();
    const unsigned kb = (unsigned)(m->bytes >> 10);
    const bool was_cut = !m->window_replay && (m->granules & 0xF0000000u) == CUT;
    if (was_cut) {
        struct radv_ps5_memory back; bool give = false;
        const unsigned n = (unsigned)(m->bytes / PAGE);
        pthread_mutex_lock(&s_lock);
        piece_t* p = &s_p[m->granules & 0x0FFFFFFFu];
        p->free |= mask(m->granule, n); p->n_free += n;
        if (p->n_free == PAGES && ++s_empty > s_keep) give = take_empty(&back);
        pthread_mutex_unlock(&s_lock);
        *m = (struct radv_ps5_memory){ .physical = -1 };
        if (give) __real_radv_ps5_memory_free(&back);
    } else __real_radv_ps5_memory_free(m);
    const unsigned us = (unsigned)(ps3_qpc_us() - t0);
    if (g_ld_ws_on) ld_ws_note('m', kb, us, was_cut ? 2u : 0u, tid(), 0, 0, 0);
    if (s_stats) { pthread_mutex_lock(&s_lock); s_st.freed++; s_st.freed_us += us; pthread_mutex_unlock(&s_lock); }
}
