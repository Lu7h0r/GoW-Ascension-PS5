/* ps5/kit/ps5_gpumem.c on the PC: eight threads make and give back blocks of all sizes through it, over a stand-in for the driver's own calls
 * that hands out separate 2 MB-aligned memory. Every block's memory is filled with its owner's mark and looked at again before it goes: no two
 * blocks may share a byte. Checked as well: size, alignment (address and physical), the window's blocks in the window's pieces, nothing left at
 * the end but what may be kept, and the way out when the system has no memory.
 *   clang -O1 -g -fsanitize=address,undefined ps5/tests/test_gpumem.c -o t -lpthread && ./t     (and with -fsanitize=thread) */
#include "../kit/ps5_gpumem.c"
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#define WIN 0x7eb000000000ull   /* the 4 GB window's stand-in (an address the sanitizers leave free) */
volatile int g_ld_ws_on; void ld_ws_note(unsigned a, unsigned b, unsigned c, unsigned d, unsigned e, unsigned f, unsigned g, unsigned h) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h; }
unsigned long long ps3_qpc_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ull + t.tv_nsec / 1000; }
static pthread_mutex_t l = PTHREAD_MUTEX_INITIALIZER; static long live, calls, limit = 1l << 40, live_bytes; static int64_t phys = 0; static uintptr_t next[2] = { WIN, 0x7ec000000000ull };
bool __real_radv_ps5_memory_alloc(uint64_t bytes, uint64_t al, bool w, struct radv_ps5_memory* out)
{
    bytes = (bytes + PAGE - 1) & ~(PAGE - 1); if (al < PAGE) al = PAGE; if (bytes >= PIECE && al < PIECE) al = PIECE;
    pthread_mutex_lock(&l); calls++;
    if (live_bytes + (long)bytes > limit) { pthread_mutex_unlock(&l); return false; }
    void* p; uintptr_t at;
    for (int tries = 0;; tries++) {   /* the next address that is free (the window comes round) */
        at = (next[!w] + al - 1) & ~(al - 1); if (w && at + bytes > WIN + (1ull << 32)) at = WIN;
        next[!w] = at + bytes; p = mmap((void*)at, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0);
        if (p == (void*)at) break;
        if (p != MAP_FAILED) munmap(p, bytes);
        if (tries > 200000) { perror("mmap"); printf("the stand-in: no place\n"); exit(2); }
    }
    phys = (phys + (int64_t)al - 1) & -(int64_t)al; const int64_t ph = phys; phys += bytes; live++; live_bytes += bytes; pthread_mutex_unlock(&l);
    *out = (struct radv_ps5_memory){ .cpu = p, .bytes = bytes, .physical = ph, .granules = w ? 0 : (uint32_t)((bytes + PIECE - 1) / PIECE) };
    return true;
}
void __real_radv_ps5_memory_free(struct radv_ps5_memory* m)
{
    if (!m->cpu) return;
    munmap(m->cpu, m->bytes); pthread_mutex_lock(&l); live--; live_bytes -= m->bytes; pthread_mutex_unlock(&l); *m = (struct radv_ps5_memory){ .physical = -1 };
}
#define FAIL(...) do { printf("WRONG: " __VA_ARGS__); printf("\n"); exit(1); } while (0)
static long blocks; static int secs = 8;
static void* work(void* a)
{
    unsigned r = 12345u + 7919u * (unsigned)(uintptr_t)a; const uint64_t me = (uintptr_t)a + 1; enum { N = 400 };
    static __thread struct { struct radv_ps5_memory m; uint64_t mark; } b[N]; uint64_t k = 0;
    for (const unsigned long long end = ps3_qpc_us() + secs * 1000000ull; ps3_qpc_us() < end;) {
        r = r * 1103515245u + 12345u; const unsigned i = (r >> 8) % N;
        if (b[i].m.cpu) {
            uint64_t* q = (uint64_t*)b[i].m.cpu;
            for (uint64_t j = 0; j < b[i].m.bytes / 8; j += 256) if (q[j] != b[i].mark + j) FAIL("a block changed while it was held");
            __wrap_radv_ps5_memory_free(&b[i].m); if (b[i].m.cpu || b[i].m.physical != -1) FAIL("a record not cleared");
            continue;
        }
        static const unsigned kb[] = { 1, 16, 16, 16, 32, 64, 80, 80, 144, 144, 272, 272, 500, 512, 528, 1024, 2048, 5000 }; static const unsigned als[] = { 0, 4096, 16384, 65536, 262144 };
        r = r * 1103515245u + 12345u; const uint64_t bytes = (uint64_t)kb[(r >> 8) % 18] << 10, al = als[(r >> 16) % 5]; const bool w = r >> 24 & 1;
        if (!__wrap_radv_ps5_memory_alloc(bytes, al, w, &b[i].m)) FAIL("no memory");
        if (b[i].m.bytes < bytes || b[i].m.bytes >= bytes + PAGE) FAIL("size %lu for %lu", (long)b[i].m.bytes, (long)bytes);
        if (al && ((uintptr_t)b[i].m.cpu % al || (uint64_t)b[i].m.physical % al)) FAIL("alignment %lu", (long)al);
        if (((uintptr_t)b[i].m.cpu >> 32 == WIN >> 32) != w) FAIL("a block of the wrong kind");
        b[i].mark = me << 56 | ++k << 24; uint64_t* q = (uint64_t*)b[i].m.cpu; for (uint64_t j = 0; j < b[i].m.bytes / 8; j += 256) q[j] = b[i].mark + j;
        __atomic_fetch_add(&blocks, 1, __ATOMIC_RELAXED);
    }
    for (int i = 0; i < N; i++) if (b[i].m.cpu) __wrap_radv_ps5_memory_free(&b[i].m);
    return NULL;
}
int main(int c, char** v)
{
    if (c > 1) secs = atoi(v[1]);
    pthread_t t[8]; for (long i = 0; i < 8; i++) pthread_create(&t[i], NULL, work, (void*)i); for (int i = 0; i < 8; i++) pthread_join(t[i], NULL);
    unsigned used = 0, empty = 0; for (unsigned i = 0; i < PIECES; i++) if (s_p[i].used) { used++; if (s_p[i].n_free == PAGES && s_p[i].free == ~(pages_t)0) empty++; }
    if (used != empty || used != s_pieces || empty != s_empty || used > s_keep || live != (long)used) FAIL("left over: %u pieces, %u unused (counted %u, %u), %ld live", used, empty, s_pieces, s_empty, live);
    printf("%ld blocks by 8 threads, %ld system calls for memory; at the end %u unused pieces kept (at most %u), nothing else\n", blocks, calls, empty, s_keep);
    /* no memory left: the unused pieces make room for a block they are not used for */
    struct radv_ps5_memory m; if (!used) FAIL("no piece left to try this with"); limit = live_bytes + (1 << 20);
    if (!__wrap_radv_ps5_memory_alloc(4 << 20, 0, false, &m)) FAIL("the unused pieces did not make room");
    __wrap_radv_ps5_memory_free(&m); if (s_pieces || live) FAIL("pieces left after the memory ran out");
    limit = 0; if (__wrap_radv_ps5_memory_alloc(16384, 0, true, &m)) FAIL("memory from nowhere"); limit = 1l << 40;
    /* 1,800 blocks as at chapter 20's start: how many system calls */
    static struct radv_ps5_memory q[1800]; calls = 0; for (int i = 0; i < 1800; i++) if (!__wrap_radv_ps5_memory_alloc((i % 6 == 4 ? 144 : i % 6 == 5 ? 80 : 16) << 10, 4096, i % 2, &q[i])) FAIL("no memory");
    printf("1,800 small blocks: %ld system calls\nOK\n", calls); for (int i = 0; i < 1800; i++) __wrap_radv_ps5_memory_free(&q[i]);
    return 0;
}
