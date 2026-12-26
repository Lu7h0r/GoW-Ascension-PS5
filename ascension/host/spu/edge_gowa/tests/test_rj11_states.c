/* R11/B660 on the captured states as they are: the lifted code against the native, through the hook: every channel command
 * with what it sends, every register that is not volatile, the whole local store but the dead stack; then the time.
 *   test_rj11_states <states at 0xB708> [repeats] */
#define _GNU_SOURCE
#include "rj_mfc.h"
#include "rj11_common.h"
int main(int argc, char** argv)
{
    rj_open(argv[1]); runs_init(); const int reps = argc > 2 ? atoi(argv[2]) : 100, id = hook_id("R11/B660"); const uint32_t entry = 0xB660;
    spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(); rj_log la = { 0 }, lb = { 0 }; int bad = 0, nt = 0; double ta = 0, tb = 0;
    for (long i = 0; i < s_n; i++) {
        rj_load(z, i); to_b660(z); rj_copy(a, z); rj_copy(b, z); la.n = lb.n = 0; rj_sp = z->gpr[1]._u32[0];
        s_log = &la; const int ha = run(a, entry, -1, 0, 0); s_log = &lb; const int hb = run(b, entry, id, 0, 0); s_log = 0;
        const long k = ops_differ(&la, &lb), p = ls_differ(a, b, rj_sp); const int r = ha ? -1 : regs_differ(a, b), c = ha ? 0 : chan_differ(a, b);
        const int e = ha != hb || k >= 0 || p >= 0 || r >= 0 || c; bad += e;
        printf("state %ld%s: %ld commands, %s", i, ha ? " (ends in the job's assertion)" : "", la.n, e ? "DIFFERENT" : "same");
        if (e) printf(" (end %d %d, command %ld, local store %lX, r%d, channels %d)", ha, hb, k, p, r, c);
        if (!e && !ha) {   /* an interrupt pending all along: the native leaves it pending and does the same */
            spu_context* const x = a; rj_copy(x, z); x->host_depth = 1; x->int_enable = 1; x->event_status = x->event_mask = 0x40; x->pc = entry;
            g_edge_mode = 1; rj_find(entry)(x); g_edge_mode = 0;
            if (regs_differ(x, b) >= 0 || ls_differ(x, b, rj_sp) >= 0 || x->event_status != 0x40 || x->event_mask != 0x40 || !x->int_enable) { printf(" (DIFFERENT with an interrupt pending)"); bad++; }
            x->event_status = x->event_mask = 0;
        }
        if (!e && !ha && reps) {
            double ba = 1e18, bb = 1e18;
            for (int q = 0; q < reps; q++) for (int w = 0; w < 2; w++) {
                spu_context* const x = w ? b : a; rj_copy(x, z); g_edge_mode = w; const double t0 = now_ns(); rj_run(x, entry); const double t = now_ns() - t0; g_edge_mode = 0;
                double* const m = w ? &bb : &ba; if (t < *m) *m = t;
            }
            printf(", %.2f -> %.2f us", ba / 1000, bb / 1000); ta += ba; tb += bb; nt++;
        }
        printf("\n");
    }
    printf("%d of %ld states bad; %d timed: %.2f -> %.2f us, %.1f%% off\n", bad, s_n, nt, ta / 1000, tb / 1000, ta ? 100 * (1 - tb / ta) : 0.0);
    return bad != 0;
}
