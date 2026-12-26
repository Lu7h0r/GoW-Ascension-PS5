/* The RenJob11 tests' common part: states at 0xB660, runs of the lifted code and of the natives through their hooks. */
#include <signal.h>
#include <ucontext.h>
#include <sys/time.h>
static uint32_t be(const uint8_t* p) { uint32_t w; memcpy(&w, p, 4); return __builtin_bswap32(w); }
static void pb(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
/* the states were taken at 0xB708, where 0xB660's first part (a function of its own in the lift) ends: the saved
 * registers from the stack and the arguments from where that part has put them make the state at 0xB660 */
static void to_b660(spu_context* c)
{
    const uint32_t sp = c->gpr[1]._u32[0];
    c->gpr[3] = c->gpr[87]; c->gpr[5] = c->gpr[99];
    static const uint8_t r[] = { 80, 82, 85, 86, 87, 88, 89, 94, 95, 96, 98, 99, 111, 112, 113, 114, 115, 126 };
    static const int o[] = { 0x10, 0x30, 0x60, 0x70, 0x80, 0x90, 0xA0, 0xF0, 0x100, 0x110, 0x130, 0x140, 0x200, 0x210, 0x220, 0x230, 0x240, 0x280 };
    for (unsigned i = 0; i < sizeof r; i++) for (int k = 0; k < 4; k++) c->gpr[r[i]]._u32[k] = be(c->ls + sp - o[i] + 4 * k);
}
static int hook_id(const char* n) { for (int i = 0; i < EDGE_HOOK_MAX; i++) if (s_hook_name[i] && !strcmp(s_hook_name[i], n)) return i; printf("no hook %s\n", n); exit(2); }
static unsigned s_csr;
static void tmr(int us) { struct itimerval t = { { 0, 0 }, { 0, us } }; setitimer(ITIMER_REAL, &t, 0); }
extern char __executable_start, etext;
static const char* s_alarm_ip;     /* where the time limit found the last run */
static void on_alarm(int s, siginfo_t* i, void* u)   /* out of the run, but never out of the C library (realloc, stdio) */
{
    (void)s; (void)i; const char* const ip = (const char*)((ucontext_t*)u)->uc_mcontext.gregs[REG_RIP];
    if (!s_halt_on) return;
    s_alarm_ip = ip;
    if (ip >= &__executable_start && ip < &etext) longjmp(s_halt_jb, 9);
    tmr(50);
}
static void runs_init(void)
{ struct sigaction a; memset(&a, 0, sizeof a); a.sa_sigaction = on_alarm; a.sa_flags = SA_SIGINFO; sigaction(SIGALRM, &a, 0); s_csr = _mm_getcsr(); }
/* a run from `entry`: 0 returned, 1 the job's own assertion, 2 stopped by the model (s_why), 7 at a snapshot, 9 no end in
 * `us` microseconds; hook: -1 the lifted code, else the hook at `entry`, whose native must do the work; fn: run this */
static int run(spu_context* c, uint32_t entry, int hook, void (*fn)(spu_context*), int us)
{
    s_halt_on = 1; const int j = setjmp(s_halt_jb);
    if (j) {
        s_halt_on = 0; g_spu_trampoline_fn = 0; g_edge_mode = 0; tmr(0);
        sigset_t m; sigemptyset(&m); sigaddset(&m, SIGALRM); sigprocmask(SIG_UNBLOCK, &m, 0); _mm_setcsr(s_csr); return j;
    }
    const uint64_t d = hook >= 0 ? g_edge_stat[hook].done : 0;
    tmr(us); c->host_depth = 1; c->int_enable = rj_int; c->event_status = 0; c->event_mask = 0; c->pc = entry; g_spu_trampoline_fn = 0;
    c->mfc_tag = c->mfc_lsa = c->mfc_eal = c->mfc_eah = c->mfc_size = c->mfc_tag_mask = 0;
    if (fn) fn(c); else { g_edge_mode = hook >= 0; rj_run(c, entry); g_edge_mode = 0; }
    s_halt_on = 0; tmr(0);
    if (hook >= 0 && g_edge_stat[hook].done == d) { printf("the native declined\n"); exit(1); }
    return 0;
}
static int regs_differ(const spu_context* a, const spu_context* b)   /* all but the volatile ones and the link's: -1 none */
{ for (int r = 0; r < 128; r++) if ((r < 2 || r == 3 || r >= 80) && memcmp(&a->gpr[r], &b->gpr[r], 16)) return r; return -1; }
static int chan_differ(const spu_context* a, const spu_context* b)
{ return a->int_enable != b->int_enable || a->mfc_tag != b->mfc_tag || a->mfc_lsa != b->mfc_lsa || a->mfc_eal != b->mfc_eal || a->mfc_eah != b->mfc_eah || a->mfc_size != b->mfc_size || a->mfc_tag_mask != b->mfc_tag_mask || a->pc != b->pc; }
static long ops_differ(const rj_log* a, const rj_log* b)             /* the first command that differs: -1 none */
{ long k = 0; while (k < a->n && k < b->n && !memcmp(&a->op[k], &b->op[k], sizeof(rj_op))) k++; return k == a->n && k == b->n ? -1 : k; }
static long ls_differ(const spu_context* a, const spu_context* b, uint32_t sp)   /* all but the dead stack: -1 none */
{ for (uint32_t p = 0; p < SPU_LS_SIZE; p += 4) if ((p < sp - 0x2000 || p >= sp) && memcmp(a->ls + p, b->ls + p, 4)) return p; return -1; }
static void put_cov(const uint8_t* c, size_t n, const char* p) { FILE* f = p ? fopen(p, "ab") : 0; if (f) { fwrite(c, 1, n, f); fclose(f); } }
