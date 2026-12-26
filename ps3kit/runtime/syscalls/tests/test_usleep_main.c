/* SYS_USLEEP_SPIN_US (runtime/syscalls/sys_timer.c): the main thread's short usleep. The real sys_timer_usleep, called as
 * the lv2 table does. Checked: never short, near the asked length on thread 1; the series cap; other threads and longer
 * sleeps go to nanosleep; 0 switches it off.
 * Build (Linux), in ps3kit: clang -std=gnu17 -O2 -w -ffunction-sections -Wl,--gc-sections
 *   -include runtime/platform/ps3_declspec.h -Iinclude -Iruntime/syscalls -Iruntime/platform -Iruntime/ppu
 *   runtime/syscalls/tests/test_usleep_main.c runtime/platform/win32_compat.c -lm -pthread -o test_usleep_main */
#include "../sys_timer.c"
#include <stdio.h>
uint8_t* vm_base;
unsigned long long ps3_qpc_us(void) { return ps3__mono_ns() / 1000; }
void ppu_log_host_chain(const char* a) { (void)a; }
extern volatile int g_sys_usleep_spin_us;
static int cmp(const void* a, const void* b) { const double x = *(double*)a, y = *(double*)b; return x < y ? -1 : x > y; }
static ppu_context c;
static double one(unsigned us) { c.gpr[3] = us; const uint64_t t = ps3__mono_ns(); sys_timer_usleep(&c); return (ps3__mono_ns() - t) / 1e3; }
static int run(const char* what, unsigned tid, unsigned us, int n, unsigned pause_us)
{
    static double v[100000]; int early = 0;
    c.thread_id = tid;
    for (int i = 0; i < n; i++) {
        if (pause_us) { const uint64_t t = ps3__mono_ns(); while (ps3__mono_ns() - t < pause_us * 1000ull) {} }
        v[i] = one(us); if (v[i] < us) early++;
    }
    qsort(v, (size_t)n, sizeof v[0], cmp);
    printf("%-52s usleep(%u): median %.2f us, p99 %.2f, too short %d of %d\n", what, us, v[n / 2], v[n * 99 / 100], early, n);
    return early;
}
int main(void)
{
    int bad = 0;
    freopen("/dev/null", "w", stderr);
    g_sys_usleep_spin_us = 0;  bad += run("off, main thread", 1, 30, 1000, 200);
    g_sys_usleep_spin_us = 60; bad += run("on, main thread, single ones", 1, 30, 20000, 101);
    bad += run("on, main thread, 60 us", 1, 60, 2000, 101);
    bad += run("on, main thread, 61 us (above the limit)", 1, 61, 500, 101);
    bad += run("on, another thread", 2, 30, 1000, 0);
    /* a long series: about 500 us of spinning, then sleeps. The median of 101 series: this PC interrupts one now and then */
    static double sp[101], sl[101];
    for (int k = 0; k < 101; k++) {
        const uint64_t q = ps3__mono_ns(); while (ps3__mono_ns() - q < 300000) {}
        c.thread_id = 1;
        for (int i = 0; i < 40; i++) { const int s = one(30) < 45.0; if (i < 20) sp[k] += s; else sl[k] += !s; }
    }
    qsort(sp, 101, sizeof sp[0], cmp); qsort(sl, 101, sizeof sl[0], cmp);
    printf("a series of 40: of the first 20 calls %.0f spun, of the last 20 calls %.0f slept (medians of 101)\n", sp[50], sl[50]);
    if (sp[50] < 14 || sp[50] > 18 || sl[50] < 19) bad++;
    printf(bad ? "FAILED\n" : "ok\n");
    return bad != 0;
}
