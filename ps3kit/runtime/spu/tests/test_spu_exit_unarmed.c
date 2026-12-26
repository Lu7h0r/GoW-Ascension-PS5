/*
 * A standalone SPURS task's EXIT ends the task even when the host thread's
 * halt landing pad is not armed (runtime/spu/spu_channels.c, v00.68
 * SPU_HALT_CTX_PAD) -- God of War: Ascension's spear freeze.
 *
 * The taskset PM syscall intercept handles EXIT (r3 = 0) with status
 * STOPPED_BY_STOP + spu_halt, and spu_halt leaves only through the thread's
 * landing pad. With that pad unarmed it returned, the intercept went on at the
 * EXIT's link, and image 3's next function (0xC1E0, a memset into LS 0 that
 * ends `bi $r0` with r0 = 0xC1E0) ran forever while the PPU waited in
 * cellSpursJoinTask2.
 *
 * Part A, synthetic: a call bracket into the syscall address the way the
 * lifter emits `bisl $r0,$r2` (0xC1DC in image 3):
 *   1. pad armed: EXIT halts (the normal path, unchanged);
 *   2. pad lost (s_spu_halt_armed cleared inside the run): EXIT still halts
 *      through the context's own pad;
 *   3. pad lost, SPU_HALT_CTX_PAD off: EXIT comes back (the old behaviour --
 *      the freeze's mechanism, reproduced);
 *   4. a run nested in another run on the same thread halts into its own frame
 *      and the outer run's pad is armed again afterwards;
 *   5. spu_halt on a context with no live run returns.
 *
 * Part B (-DTEST_IMAGE3, needs the lifted image and a local store dump): image
 * 3's real _exit path (0x3060 -> 0xCE40 -> 0xC1A8 -> EXIT) on the local store
 * the console dumped at the livelock (spu_livelock_0C1E0.ls), with the pad
 * lost: the run must end halted. With argument "old" the pad fallback is off
 * and the run must still be spinning at 0xC1E0 after 2 s (the v00.65-v00.67
 * livelock, run in a child process that the parent kills).
 *
 * Build (from ps3kit/; add for part B: -DTEST_IMAGE3 -I ../ascension/src/spu
 *   ../ascension/src/spu/spu_0002_at_00689000/spu_recomp.c):
 *   clang -std=gnu17 -O1 -march=x86-64-v2 -I include -I runtime/spu -I runtime/platform \
 *         -o /tmp/test_spu_exit_unarmed runtime/spu/tests/test_spu_exit_unarmed.c \
 *         runtime/spu/spu_drain.c runtime/spu/spu_lockstep.c \
 *         runtime/spu/spu_coherency.c runtime/spu/spu_workload.c \
 *         runtime/spu/spurs_policy.c runtime/spu/spurs_job.c \
 *         runtime/spu/spu_tsp_weak.c runtime/spu/spu_vm_pagemap.c \
 *         runtime/spu/spurs_policy_blob_weak.c runtime/spu/spu_interp.c \
 *         runtime/platform/win32_compat.c -lpthread -lm
 *   /tmp/test_spu_exit_unarmed [<spu_livelock_0C1E0.ls> [old]]
 *
 * Exit code: 0 if all passed, 1 if any failed.
 */

#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static uint8_t g_guest_mem[1u << 20];
uint8_t* vm_base = g_guest_mem;
uint32_t ppu_vm_size = 0;

#include "../spu_channels.c"

static int g_pass, g_fail;
#define CHECK(cond, ...) do { if (cond) { g_pass++; } else { g_fail++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
                                fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

#define T_IMG 61          /* an image id with nothing lifted at 0xA70: the intercept's "standalone" case */
#define T_LINK 0xC1E0u

static int g_came_back;   /* the code after the EXIT call ran */
static int g_lose_pad;    /* clear the thread's pad inside the run, as at the spear */

static void put32(spu_context* c, uint32_t lsa, uint32_t v)
{
    c->ls[lsa] = (uint8_t)(v >> 24); c->ls[lsa + 1] = (uint8_t)(v >> 16);
    c->ls[lsa + 2] = (uint8_t)(v >> 8); c->ls[lsa + 3] = (uint8_t)v;
}

/* `il $r3,0 ; bisl $r0,$r2` with r2 = 0xA70, as the lifter emits it (image 3 0xC1C8..0xC1DC). */
static void t_exit_call(spu_context* ctx)
{
    if (g_lose_pad) s_spu_halt_armed = 0;
    ctx->gpr[3] = spu_make_preferred_u32(0);
    ctx->gpr[2] = spu_make_preferred_u32(SPURS_TASKSET_PM_SYSCALL_LS);
    {   uint32_t _tg = ctx->gpr[2]._u32[0]; ctx->gpr[0] = spu_make_preferred_u32(T_LINK);
        int32_t _si = (int32_t)ctx->image_id; ctx->pc = _tg; ctx->host_depth++; spu_indirect_branch(ctx);
        SPU_CALL_END(ctx, T_LINK, _si); }
    g_came_back = 1;     /* where image 3 runs 0xC1E0 */
    ctx->pc = 0x3070;    /* return (bi r0) to t_mid's bracket */
}
/* The task's outer frames: two call brackets above the EXIT, like 0x3060 -> 0xC1A8 (depth 4 in the real task). */
static void t_mid(spu_context* ctx)
{
    ctx->gpr[0] = spu_make_preferred_u32(0x3070);
    { int32_t _si = (int32_t)ctx->image_id; ctx->host_depth++; t_exit_call(ctx); SPU_CALL_END(ctx, 0x3070, _si); }
    ctx->pc = 0x30E4;    /* return (bi r0) to t_entry's bracket */
}
static void t_entry(spu_context* ctx)
{
    ctx->gpr[0] = spu_make_preferred_u32(0x30E4);
    { int32_t _si = (int32_t)ctx->image_id; ctx->host_depth++; t_mid(ctx); SPU_CALL_END(ctx, 0x30E4, _si); }
}

static spu_context* new_task_ctx(void)
{
    spu_context* c = (spu_context*)malloc(sizeof *c);
    spu_context_init(c, 0);
    c->image_id = T_IMG;
    c->status = SPU_STATUS_RUNNING;
    c->gpr[1] = spu_make_preferred_u32(0x3FFF0);
    put32(c, 0x27C4, SPURS_TASKSET_PM_SYSCALL_LS);   /* syscallAddr, as spu_workload.c plants it */
    return c;
}

static int run_task(spu_context* c, int lose, int pad_on)
{
    g_came_back = 0; g_lose_pad = lose; s_halt_ctx_pad = pad_on;
    return spu_run_with_halt(t_entry, c);
}

/* Case 4: a run nested in the task's run (another context, same thread). */
static spu_context* g_inner;
static int g_inner_halted, g_outer_armed_after;
static void t_inner_entry(spu_context* ctx) { ctx->status = SPU_STATUS_STOPPED_BY_STOP; spu_halt(ctx); g_came_back = 2; }
static void t_outer_entry(spu_context* ctx)
{
    g_inner_halted = spu_run_with_halt(t_inner_entry, g_inner);
    g_outer_armed_after = s_spu_halt_armed && g_inner->halt_pad == NULL && ctx->halt_pad != NULL;
    t_entry(ctx);
}

static void part_a(void)
{
    spu_context* c = new_task_ctx();
    int h = run_task(c, 0, 1);
    CHECK(h == 1 && !g_came_back && c->status == SPU_STATUS_STOPPED_BY_STOP,
          "armed pad: EXIT must halt (halted=%d came_back=%d status=0x%X)", h, g_came_back, c->status);
    CHECK(c->halt_pad == NULL && !s_spu_halt_armed, "armed pad: the run must leave no pad behind");

    c = new_task_ctx();
    h = run_task(c, 1, 1);
    CHECK(h == 1 && !g_came_back && c->status == SPU_STATUS_STOPPED_BY_STOP,
          "lost pad: EXIT must halt through the context's pad (halted=%d came_back=%d)", h, g_came_back);
    CHECK(c->halt_pad == NULL && !s_spu_halt_armed, "lost pad: the run must leave no pad behind");

    c = new_task_ctx();
    h = run_task(c, 1, 0);
    CHECK(h == 0 && g_came_back == 1, "lost pad, SPU_HALT_CTX_PAD=0: EXIT comes back as before (halted=%d came_back=%d)",
          h, g_came_back);

    c = new_task_ctx();
    g_inner = new_task_ctx();
    g_came_back = 0; g_lose_pad = 1; s_halt_ctx_pad = 1;
    h = spu_run_with_halt(t_outer_entry, c);
    CHECK(g_inner_halted == 1 && g_outer_armed_after, "nested run: inner halts into its frame (%d), outer pad back (%d)",
          g_inner_halted, g_outer_armed_after);
    CHECK(h == 1 && !g_came_back, "nested run: outer EXIT with its pad lost still halts (halted=%d came_back=%d)", h,
          g_came_back);

    spu_context* idle = new_task_ctx();
    s_halt_ctx_pad = 1;
    spu_halt(idle);   /* no run: returns */
    CHECK(1, "spu_halt with no live run returns");
}

#ifdef TEST_IMAGE3
extern void spu_0002_at_00689000_spu_recomp_register(void);
extern void spu_0002_at_00689000_spu_func_00003060(spu_context*);
extern void spu_begin_image(int);
static void img3_exit_path(spu_context* ctx)
{
    s_spu_halt_armed = 0;   /* the spear: the thread's pad is gone when the task reaches exit */
    spu_0002_at_00689000_spu_func_00003060(ctx);
}
static int part_b(const char* ls_path, int old)
{
    spu_begin_image(3);
    spu_0002_at_00689000_spu_recomp_register();
    spu_context* c = (spu_context*)malloc(sizeof *c);
    spu_context_init(c, 0);
    FILE* f = fopen(ls_path, "rb");
    if (!f || fread(c->ls, 1, SPU_LS_SIZE, f) != SPU_LS_SIZE) { fprintf(stderr, "cannot read %s\n", ls_path); return 1; }
    fclose(f);
    c->image_id = 3;
    c->status = SPU_STATUS_RUNNING;
    /* 0x3060 is entered from exit() (0xC0D8, frame at 0x3FFA0) with the exit code in r3; it pushes no frame. */
    c->gpr[1] = spu_make_preferred_u32(0x3FFA0);
    c->gpr[3] = spu_make_preferred_u32(0);
    c->gpr[0] = spu_make_preferred_u32(0xC100);
    c->pc = 0x3060;
    s_halt_ctx_pad = old ? 0 : 1;
    if (!old) {
        const int h = spu_run_with_halt(img3_exit_path, c);
        CHECK(h == 1 && c->status == SPU_STATUS_STOPPED_BY_STOP && (c->gpr[0]._u32[0] & SPU_LS_MASK) == 0xC1E0,
              "image 3 _exit with the pad lost: the task must end at its EXIT (halted=%d status=0x%X link=0x%05X)",
              h, c->status, c->gpr[0]._u32[0] & SPU_LS_MASK);
        return 0;
    }
    pid_t p = fork();
    if (p == 0) { alarm(4); spu_run_with_halt(img3_exit_path, c); _exit(0); }   /* returning = no livelock */
    sleep(2);
    int st = 0;
    const pid_t w = waitpid(p, &st, WNOHANG);
    if (w == 0) { kill(p, SIGKILL); waitpid(p, &st, 0); }
    CHECK(w == 0, "image 3 _exit with the pad lost and SPU_HALT_CTX_PAD=0: still spinning after 2 s (the old freeze)");
    return 0;
}
#endif

int main(int argc, char** argv)
{
    part_a();
#ifdef TEST_IMAGE3
    if (argc > 1) part_b(argv[1], argc > 2 && !strcmp(argv[2], "old"));
#else
    (void)argc; (void)argv;
#endif
    fprintf(stderr, "%s: %d passed, %d failed\n", g_fail ? "FAILED" : "OK", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
