/* ps3_trace.c -- see ps3_trace.h */
#include "ps3emu/ps3_trace.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#define tr_sleep_ms(ms) Sleep((DWORD)(ms))
#else
#include <time.h>
static void tr_sleep_ms(int ms) { struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000l }; nanosleep(&ts, 0); }
#endif
extern unsigned long long ps3_qpc_us(void);
#if defined(_MSC_VER) && !defined(__clang__)
#define TR_TLS __declspec(thread)
#else
#define TR_TLS __thread
#endif
#define TR_N (1u << 18)
typedef struct { uint64_t t0; uint32_t len; uint32_t a; uint16_t kind, id; uint32_t pad; } tr_ev;   /* 24 bytes */
volatile int g_ps3_tr_on;
uint32_t g_ps3_tr_main_tid = 0x01000000u;
static tr_ev* s_ev;
static volatile uint32_t s_w;
static TR_TLS int t_ovl;
static TR_TLS struct { unsigned long long t0, last; int kind, id; } t_turn;

void ps3_tr_span(int kind, int id, uint32_t a, unsigned long long t0, unsigned long long t1)
{
    if (!g_ps3_tr_on || !s_ev) return;
    const uint32_t i = __atomic_fetch_add(&s_w, 1u, __ATOMIC_RELAXED);
    if (i >= TR_N) return;   /* full: the rest of the capture is left out */
    tr_ev* e = &s_ev[i];
    e->t0 = t0; e->len = (uint32_t)(t1 > t0 ? t1 - t0 : 0); e->a = a; e->kind = (uint16_t)kind; e->id = (uint16_t)id;
}
void ps3_tr_turn(int kind, int id)
{
    const unsigned long long now = ps3_qpc_us();
    if (t_turn.kind == kind && t_turn.id == id && now - t_turn.last < 100u) { t_turn.last = now; return; }
    if (t_turn.kind && t_turn.last > t_turn.t0) ps3_tr_span(t_turn.kind, t_turn.id, 0, t_turn.t0, t_turn.last);
    t_turn.kind = kind; t_turn.id = id; t_turn.t0 = t_turn.last = now;
}
void ps3_tr_set_ovl(int ovl) { t_ovl = ovl; }

#define JL_N (6u << 20)   /* words: 24 MB, only while a log is taken */
volatile int g_ps3_jl_on;
static uint32_t* s_jl; static volatile uint32_t s_jw;
void ps3_jl_put(int kind, const uint32_t* w, uint32_t n)
{
    if (!g_ps3_jl_on || !s_jl) return;
    const uint32_t i = __atomic_fetch_add(&s_jw, n + 3u, __ATOMIC_RELAXED);
    if (i + n + 3u > JL_N) return;
    const unsigned long long t = ps3_qpc_us();
    s_jl[i + 1] = (uint32_t)t; s_jl[i + 2] = (uint32_t)(t >> 32);
    memcpy(s_jl + i + 3, w, n * 4u);
    __atomic_store_n(&s_jl[i], (uint32_t)kind << 16 | (n + 3u), __ATOMIC_RELEASE);
}
int ps3_jl_capture(int ms, const char* path, char* out, unsigned long size)
{
    const char* e = getenv("PS3_TRACE");
    if (e && *e == '0') { snprintf(out, size, "joblog: switched off (PS3_TRACE=0)\n"); return 0; }
    if (ms < 10) ms = 10;
    if (ms > 1000) ms = 1000;
    if (g_ps3_jl_on || s_jl) { snprintf(out, size, "joblog: one is running\n"); return 0; }
    s_jl = (uint32_t*)calloc(JL_N, 4);
    if (!s_jl) { snprintf(out, size, "joblog: no memory\n"); return 0; }
    s_jw = 0;
    __atomic_store_n(&g_ps3_jl_on, 1, __ATOMIC_SEQ_CST);
    tr_sleep_ms(ms);
    __atomic_store_n(&g_ps3_jl_on, 0, __ATOMIC_SEQ_CST);
    tr_sleep_ms(20);
    const uint32_t n = s_jw < JL_N ? s_jw : JL_N;
    FILE* f = fopen(path, "wb");
    size_t wr = 0;
    if (f) { wr = fwrite(s_jl, 4, n, f); fclose(f); }
    snprintf(out, size, "joblog: %u words in %d ms%s, %u written to %s\n", (unsigned)s_jw, ms, s_jw > JL_N ? " (full)" : "", (unsigned)wr, path);
    uint32_t* old = s_jl; s_jl = 0; tr_sleep_ms(20); free(old);
    return 1;
}
int  ps3_tr_ovl(void) { return t_ovl; }

int ps3_tr_capture(int ms, const char* path, char* out, unsigned long size)
{
    const char* e = getenv("PS3_TRACE");
    if (e && *e == '0') { snprintf(out, size, "trace: switched off (PS3_TRACE=0)\n"); return 0; }
    if (ms < 10) ms = 10;
    if (ms > 4000) ms = 4000;
    if (g_ps3_tr_on) { snprintf(out, size, "trace: one is running\n"); return 0; }
    s_ev = (tr_ev*)calloc(TR_N, sizeof(tr_ev));
    if (!s_ev) { snprintf(out, size, "trace: no memory\n"); return 0; }
    s_w = 0;
    __atomic_store_n(&g_ps3_tr_on, 1, __ATOMIC_SEQ_CST);
    tr_sleep_ms(ms);
    __atomic_store_n(&g_ps3_tr_on, 0, __ATOMIC_SEQ_CST);
    tr_sleep_ms(20);   /* a span being written */
    const uint32_t n = s_w < TR_N ? s_w : TR_N;
    FILE* f = fopen(path, "wb");
    size_t wr = 0;
    if (f) { wr = fwrite(s_ev, sizeof(tr_ev), n, f); fclose(f); }
    snprintf(out, size, "trace: %u spans in %d ms%s, %u written to %s\n", (unsigned)s_w, ms, s_w > TR_N ? " (full)" : "",
             (unsigned)wr, path);
    /* the buffer stays until the next capture begins would leak: hand it back once no hook can still hold it */
    tr_ev* old = s_ev; s_ev = 0; tr_sleep_ms(20); free(old);
    return 1;
}
