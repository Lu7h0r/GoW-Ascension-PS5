/* The PS5 port's word locks in vkd3d (include/private/vkd3d_common.h, VKD3D_WORD_LOCKS), on the PC over Linux's futex:
 *   clang -O2 -pthread -D__PROSPERO__ -DTEST_LOCKS -I<vkd3d>/include -I<vkd3d>/include/private ps5/tests/test_vkd3d_word_locks.c -o t && ./t
 * 1. a counter under one mutex from many threads, 2. a bounded queue with signal and broadcast, signalled with and
 * without the mutex held; 3. a thread that sleeps while nobody holds up the wake. A lost wake-up shows as a hang: the alarm ends it. */
#define _GNU_SOURCE
#include <errno.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <unistd.h>
static unsigned long g_waits, g_wakes;
static long fut(void* p, int op, unsigned v) { return syscall(SYS_futex, p, op, v, NULL, NULL, 0); }
#define VKD3D_WORD_WAIT(p, v) (__atomic_fetch_add(&g_waits, 1, __ATOMIC_RELAXED), fut((void*)(p), FUTEX_WAIT_PRIVATE, (v)))
#define VKD3D_WORD_WAKE(p, n) (__atomic_fetch_add(&g_wakes, 1, __ATOMIC_RELAXED), fut((void*)(p), FUTEX_WAKE_PRIVATE, (n)))
#include LOCKS_H
#define T 16
static struct vkd3d_mutex m = VKD3D_MUTEX_INITIALIZER, qm;
static struct vkd3d_cond notempty, notfull;
static unsigned long long counter; static int inside;
static void* count(void* a) { for (int i = 0; i < 2000000; i++) { vkd3d_mutex_lock(&m); if (inside++) abort(); counter++; inside--; vkd3d_mutex_unlock(&m); if (!(i & 1023)) sched_yield(); } return a; }
static unsigned q[8], qh, qt; static unsigned long long insum, outsum; static int done;
#define N 1500000
static void* prod(void* a) {
    unsigned s = (unsigned)(size_t)a * 7919u + 1; unsigned long long sum = 0;
    for (int i = 0; i < N; i++) {
        s = s * 1664525u + 1013904223u; const unsigned v = s | 1;
        vkd3d_mutex_lock(&qm); while (qt - qh == 8) vkd3d_cond_wait(&notfull, &qm);
        q[qt++ & 7] = v; sum += v;
        if (s & 0x100) { vkd3d_cond_signal(&notempty); vkd3d_mutex_unlock(&qm); } else { vkd3d_mutex_unlock(&qm); vkd3d_cond_signal(&notempty); }
    }
    __atomic_fetch_add(&insum, sum, __ATOMIC_SEQ_CST); return 0; }
static void* cons(void* a) {
    unsigned long long sum = 0; unsigned n = 0;
    for (;;) {
        vkd3d_mutex_lock(&qm); while (qt == qh && !done) vkd3d_cond_wait(&notempty, &qm);
        if (qt == qh) { vkd3d_mutex_unlock(&qm); break; }
        sum += q[qh++ & 7]; vkd3d_mutex_unlock(&qm);
        if (++n & 15) vkd3d_cond_signal(&notfull); else vkd3d_cond_broadcast(&notfull);
    }
    __atomic_fetch_add(&outsum, sum, __ATOMIC_SEQ_CST); return a; }
static struct vkd3d_mutex em; static struct vkd3d_cond ec; static int sig, ack;
static void* sleeper(void* a) { for (int i = 1; i <= 100000; i++) { vkd3d_mutex_lock(&em); while (sig < i) vkd3d_cond_wait(&ec, &em); ack = i; vkd3d_mutex_unlock(&em); vkd3d_cond_broadcast(&ec); } return a; }
int main(void) {
    pthread_t t[2 * T]; alarm(150);
    for (int i = 0; i < T; i++) pthread_create(&t[i], 0, count, 0);
    for (int i = 0; i < T; i++) pthread_join(t[i], 0);
    printf("counter %llu (%s), %lu waits, %lu wakes\n", counter, counter == 2000000ull * T ? "right" : "WRONG", g_waits, g_wakes);
    vkd3d_mutex_init(&qm); vkd3d_cond_init(&notempty); vkd3d_cond_init(&notfull);
    for (int i = 0; i < T; i++) pthread_create(&t[i], 0, i < T / 2 ? prod : cons, (void*)(size_t)i);
    for (int i = 0; i < T / 2; i++) pthread_join(t[i], 0);
    vkd3d_mutex_lock(&qm); done = 1; vkd3d_mutex_unlock(&qm); vkd3d_cond_broadcast(&notempty);
    for (int i = T / 2; i < T; i++) pthread_join(t[i], 0);
    printf("queue in %llu out %llu (%s), %lu waits, %lu wakes, waiters left %u %u\n", insum, outsum, insum == outsum ? "right" : "WRONG", g_waits, g_wakes, notempty.waiters, notfull.waiters);
    vkd3d_mutex_init(&em); vkd3d_cond_init(&ec); pthread_create(&t[0], 0, sleeper, 0);
    for (int i = 1; i <= 100000; i++) { vkd3d_mutex_lock(&em); sig = i; vkd3d_mutex_unlock(&em); vkd3d_cond_broadcast(&ec); vkd3d_mutex_lock(&em); while (ack < i) vkd3d_cond_wait(&ec, &em); vkd3d_mutex_unlock(&em); }
    pthread_join(t[0], 0); printf("ping-pong 100000 (right), %lu waits, %lu wakes\n", g_waits, g_wakes);
    return !(counter == 2000000ull * T && insum == outsum); }
