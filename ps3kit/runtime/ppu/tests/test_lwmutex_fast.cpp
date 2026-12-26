// The runtime's sys_lwmutex (ppu_sysprx.cpp) under threads: LWM_FAST=1 (the word) against LWM_FAST=0 (the semaphore).
// The file itself is included, so its handlers run as the guest calls them.
//   1. exclusion: threads lock (some again while they hold it), with trylock and timeouts among them, count in a plain
//      variable, wait on an lwcond now and then; the counts and the owner/recursion words must come out right.
//   2. a lock released by another thread, a release of a free one, a timeout that runs out, a mutex created anew while held.
//   3. what it costs: lock + unlock alone; how late a waiter goes on after the release.
// g++/clang++ -I runtime/ppu ... test_lwmutex_fast.cpp win32_compat.c -lpthread   (tools/test_lwmutex_fast.sh)
#include "ppu_sysprx.cpp"
#include <atomic>
#include <thread>
#include <vector>
#include <algorithm>
#include <sys/mman.h>
#include <x86intrin.h>
extern "C" { uint8_t* vm_base; volatile long long g_gcm_ref_pub_count;
unsigned long long ppu_thread_cpu_us(unsigned) { return 0; } unsigned ppu_thread_prof_pc(unsigned) { return 0; }
uint32_t vm_read32(uint64_t a) { return __builtin_bswap32(__atomic_load_n((uint32_t*)(vm_base + (uint32_t)a), __ATOMIC_RELAXED)); }
void vm_write32(uint64_t a, uint32_t v) { __atomic_store_n((uint32_t*)(vm_base + (uint32_t)a), __builtin_bswap32(v), __ATOMIC_RELAXED); }
uint64_t vm_read64(uint64_t a) { return __builtin_bswap64(*(uint64_t*)(vm_base + (uint32_t)a)); }
void vm_write64(uint64_t a, uint64_t v) { *(uint64_t*)(vm_base + (uint32_t)a) = __builtin_bswap64(v); }
}
extern "C" { void ps3_hle_register_ctx(uint32_t, const char*, void (*)(ppu_context*)) {} void ppu_register_function(uint64_t, void (*)(ppu_context*)) {}
unsigned long long ps3_qpc_us(void) { return ps3__mono_ns() / 1000ull; } }
extern "C" { int mpnet_on(void) { return 0; } void ps3_net_host_register(unsigned int (*)(unsigned int, unsigned int)) {} void np_score_register_ctx(void) {} void cellSaveData_register_ctx_handlers(void) {} }
static int bad;
#define CHECK(c) do { if (!(c)) { printf("  FAILED line %d: %s\n", __LINE__, #c); bad++; } } while (0)
static ppu_context mk(uint32_t tid) { ppu_context c; memset(&c, 0, sizeof c); c.thread_id = tid; return c; }
static uint64_t call(void (*f)(ppu_context*), ppu_context* c, uint64_t a, uint64_t b = 0) { c->gpr[3] = a; c->gpr[4] = b; f(c); return c->gpr[3]; }
static unsigned long long now_ns(void) { return ps3__mono_ns(); }
static void spin_ns(unsigned ns) { const unsigned long long e = now_ns() + ns; while (now_ns() < e) _mm_pause(); }

static void exclusion(int nthr, int calls, uint64_t seed)
{
    enum { NM = 3 };
    static long plain[NM]; static std::atomic<int> in[NM]; std::atomic<long> want[NM], tmo{0}, busy{0}, again{0}, conds{0};
    ppu_context m = mk(99);
    for (int i = 0; i < NM; i++) { plain[i] = 0; in[i] = 0; want[i] = 0; call(sys_lwmutex_create, &m, 0x1000 + i * 24, 0); vm_write32(0x2000 + i * 8, 0x1000 + i * 24); }
    std::vector<std::thread> t;
    for (int k = 0; k < nthr; k++) t.emplace_back([&, k] {
        ppu_context c = mk(k + 1); uint64_t r = (seed * 977 + k) * 0x9E3779B97F4A7C15ull | 1;
        for (int i = 0; i < calls; i++) {
            r ^= r << 13; r ^= r >> 7; r ^= r << 17;
            const int q = (int)((r >> 20) % NM); const uint32_t a = 0x1000 + q * 24; const unsigned op = (r >> 8) & 15;
            uint64_t rc = op == 0 ? call(sys_lwmutex_trylock, &c, a) : call(sys_lwmutex_lock, &c, a, op == 1 ? 1000 : 0);
            if (rc) { if ((uint32_t)rc != 0x8001000Bu) bad++; (op == 0 ? busy : tmo)++; continue; }
            if (in[q].fetch_add(1)) bad++;
            if (vm_read32(a) != (uint32_t)k + 1 || vm_read32(a + 12) != 1) bad++;
            plain[q]++; want[q]++;
            if (op == 2) { if (call(sys_lwmutex_lock, &c, a) || vm_read32(a + 12) != 2) bad++; plain[q]++; want[q]++; call(sys_lwmutex_unlock, &c, a); again++; }
            if (op > 9) spin_ns((r >> 40) % 3000);
            if ((r >> 32) % 997 == 0) { in[q]--; call(sys_lwcond_wait, &c, 0x2000 + q * 8); if (in[q].fetch_add(1)) bad++; if (vm_read32(a) != (uint32_t)k + 1) bad++; conds++; }
            in[q]--;
            call(sys_lwmutex_unlock, &c, a);
        }
    });
    for (auto& x : t) x.join();
    for (int i = 0; i < NM; i++) CHECK(plain[i] == want[i].load());
    printf("  %d threads, %d locks each: counts right; %ld timed out, %ld busy, %ld taken twice, %ld condition waits\n", nthr, calls, tmo.load(), busy.load(), again.load(), conds.load());
}
static void corners(void)
{
    ppu_context a = mk(1), b = mk(2); const uint32_t m = 0x3000;
    call(sys_lwmutex_create, &a, m, 0);
    call(sys_lwmutex_unlock, &a, m); call(sys_lwmutex_unlock, &a, m);          /* free: nothing happens */
    CHECK(call(sys_lwmutex_lock, &a, m) == 0); CHECK((uint32_t)call(sys_lwmutex_trylock, &b, m) == 0x8001000Bu);
    unsigned long long t0 = now_ns(); CHECK((uint32_t)call(sys_lwmutex_lock, &b, m, 5000) == 0x8001000Bu); const double ms = (now_ns() - t0) / 1e6;
    CHECK(ms >= 4.9 && ms < 60); CHECK(vm_read32(m) == 1);
    std::thread w([&] { CHECK(call(sys_lwmutex_lock, &b, m) == 0); }); Sleep(5); CHECK(vm_read32(m) == 1);
    ppu_context c = mk(3); call(sys_lwmutex_unlock, &c, m); w.join(); CHECK(vm_read32(m) == 2);   /* by a third thread */
    call(sys_lwmutex_create, &a, m, 0); CHECK(call(sys_lwmutex_trylock, &a, m) == 0);            /* made anew while held */
    call(sys_lwmutex_unlock, &a, m);
    printf("  corners: %s\n", bad ? "FAILED" : "ok");
}
static double med(std::vector<double>& v, double q) { std::sort(v.begin(), v.end()); return v[(size_t)(q * (v.size() - 1))]; }
static void cost(void)
{
    ppu_context a = mk(1), b = mk(2); const uint32_t m = 0x4000; call(sys_lwmutex_create, &a, m, 0);
    double best = 1e9;
    for (int r = 0; r < 20; r++) { const unsigned long long t = now_ns(); for (int i = 0; i < 20000; i++) { call(sys_lwmutex_lock, &a, m); call(sys_lwmutex_unlock, &a, m); } best = std::min(best, (now_ns() - t) / 20000.0); }
    printf("  lock + unlock, nobody else: %.1f ns\n", best);
    static const unsigned hold[] = { 5000, 40000, 150000, 400000 };
    for (unsigned h : hold) {
        std::vector<double> late, unl; std::atomic<int> st{0}; std::atomic<unsigned long long> rel{0};
        std::thread o([&] { for (int i = 0; i < 400; i++) { while (st != 0) _mm_pause(); call(sys_lwmutex_lock, &b, m); st = 1; spin_ns(h);
            const unsigned long long t = now_ns(); rel = t; call(sys_lwmutex_unlock, &b, m); unl.push_back((now_ns() - t) / 1000.0); while (st != 2) _mm_pause(); st = 0; } });
        for (int i = 0; i < 400; i++) { while (st != 1) _mm_pause(); call(sys_lwmutex_lock, &a, m); const unsigned long long t = now_ns(); late.push_back((t - rel) / 1000.0);
            call(sys_lwmutex_unlock, &a, m); st = 2; while (st == 2) _mm_pause(); }
        o.join();
        printf("  held %3u us by another: the main thread goes on %.2f us after the release (p90 %.2f), the release itself %.2f us (p90 %.2f)\n", h / 1000, med(late, .5), med(late, .9), med(unl, .5), med(unl, .9));
    }
}
int main(int argc, char** argv)
{
    vm_base = (uint8_t*)mmap(0, 1ull << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    printf("LWM_FAST %d, spin %d us\n", lwm_fast(), (int)g_lwm_spin_us);
    corners();
    for (int s = 1; s <= 3; s++) { exclusion(2, 60000, s); exclusion(4, 40000, s); }
    exclusion(16, 8000, 4);
    cost();
    printf(bad ? "FAILED (%d)\n" : "ok\n", bad);
    return bad != 0;
}
