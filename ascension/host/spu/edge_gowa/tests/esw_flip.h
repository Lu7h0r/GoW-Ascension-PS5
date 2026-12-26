/* v00.99, tests only: FLIP=1 starts a thread that writes 0, 1 or 2 to every switch of edge_sw99.h all the time, as the lab
 * may at any moment of a call. */
#ifndef GOWA_ESW_FLIP_H
#define GOWA_ESW_FLIP_H
#include <pthread.h>
#include <stdlib.h>
#include "edge_gowa/edge_sw99.h"
static unsigned long long s_flips;
static void* esw_flip_thread(void* p)
{
    uint64_t r = 0x9E3779B97F4A7C15ull;
    (void)p;
    for (;;) {
        r ^= r << 13; r ^= r >> 7; r ^= r << 17;
        g_edge_sw99[(r >> 8) % ESW_N] = (int)((r >> 20) % 3u);
        for (volatile uint32_t w = (uint32_t)(r >> 40) & 255u; w; w--) {}
        s_flips++;
    }
    return NULL;
}
static int esw_flip_start(void)
{
    pthread_t t;
    return getenv("FLIP") && !pthread_create(&t, NULL, esw_flip_thread, NULL) && !pthread_detach(t);
}
static void esw_flip_said(int on) { if (on) printf("(another thread wrote the switches %llu times meanwhile)\n", s_flips); }
#endif
