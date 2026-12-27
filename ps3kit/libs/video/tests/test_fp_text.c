/* rsx_strstr.h and the text functions of rsx_fp_decompiler.c that use it, against the C library's strstr and the plain ways they replaced.
 *   clang -O2 -I.. -I../../../include tests/test_fp_text.c -o t && ./t [shader text files ...]
 * Texts end right before a page that may not be touched, at every alignment. With files: the same comparison on them as well. */
#include "rsx_strstr.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
typedef uint32_t u32;
int rsx_fp_apply_shader_window_scaled(char* hlsl, u32 out_size, u32 shader_window, const char* inv_scale);
int rsx_fp_apply_unnorm_scale(char* hlsl, u32 hlsl_size, u32 unnorm_mask, const u32 dim[][2], u32 cube_mask);
int rsx_fp_apply_srgb_output(char* hlsl, u32 capacity);
int old_rsx_fp_apply_shader_window_scaled(char* hlsl, u32 out_size, u32 shader_window, const char* inv_scale);   /* v01.06's file, its names with old_ in front */
int old_rsx_fp_apply_unnorm_scale(char* hlsl, u32 hlsl_size, u32 unnorm_mask, const u32 dim[][2], u32 cube_mask);
int old_rsx_fp_apply_srgb_output(char* hlsl, u32 capacity);
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static unsigned r = 1; static unsigned rnd(unsigned n) { r = r * 1103515245u + 12345u; return (r >> 8) % n; }
static char* page_end(size_t n)   /* n bytes, the next one is forbidden */
{
    static char* m; const size_t all = 1u << 20;
    if (!m) { m = mmap(NULL, all + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); mprotect(m + all, 4096, PROT_NONE); }
    return m + all - n;
}
#ifdef WITH_OLD
static double t_old, t_new; static long same;
static void both(const char* text)
{
    static char a[262144], b[262144]; const size_t n = strlen(text);
    if (n > 200000) return;
    static const char* const sc[] = { NULL, "fp_alpha.y" }; u32 dim[16][2]; for (int i = 0; i < 16; i++) { dim[i][0] = 1u << rnd(12); dim[i][1] = 720; }
    const u32 win = 720u | rnd(2) << 12 | rnd(2) << 16, un = rnd(65536), cube = rnd(65536) & rnd(65536); const char* s = sc[rnd(2)]; const u32 cap = rnd(8) ? sizeof a : (u32)n + 1 + rnd(400);
    memcpy(a, text, n + 1); memcpy(b, text, n + 1); double t0 = now();
    const int x1 = old_rsx_fp_apply_srgb_output(a, cap), x2 = old_rsx_fp_apply_unnorm_scale(a, cap, un, dim, cube), x3 = old_rsx_fp_apply_shader_window_scaled(a, cap, win, s); const double t1 = now();
    const int y1 = rsx_fp_apply_srgb_output(b, cap), y2 = rsx_fp_apply_unnorm_scale(b, cap, un, dim, cube), y3 = rsx_fp_apply_shader_window_scaled(b, cap, win, s); t_new += now() - t1; t_old += t1 - t0;
    if (x1 != y1 || x2 != y2 || x3 != y3 || strcmp(a, b)) { printf("WRONG: a text came out otherwise (%d %d %d, %d %d %d)\n", x1, x2, x3, y1, y2, y3); exit(1); }
    same++;
}
#endif
int main(int c, char** v)
{
    static const char* const needles[] = { "rsx_tex[3].Sample(rsx_samp[3],", "    return ", "input.position", "ab", "a", "", "aab", "struct PSOutput", ";\n}\n" };
    long n = 0;
    for (int k = 0; k < 400000; k++) {
        const char* nd = needles[rnd(9)]; const size_t len = rnd(200); char* t = page_end(len + 1);
        for (size_t i = 0; i < len; i++) t[i] = "ab reint.;\n}"[rnd(12)];
        for (int q = rnd(4); q--;) { const size_t m = strlen(nd), cut = rnd(4) ? m : rnd((unsigned)m + 1); if (cut <= len) memcpy(t + rnd((unsigned)(len - cut) + 1), nd, cut); }
        t[len] = 0;
        if (rsx_strstr(t, nd) != strstr(t, nd)) { printf("WRONG: \"%s\" in \"%s\"\n", nd, t); return 1; }
        n++;
    }
    printf("%ld searches, every answer strstr's\n", n);
#ifdef WITH_OLD
    for (int k = 0; k < 20000; k++) {
        static char t[40000]; size_t o = 0; const int mrt = rnd(2);
        if (mrt) o += (size_t)sprintf(t + o, "struct PSOutput {\n    float4 t0 : SV_TARGET0;\n    float4 t%u : SV_TARGET%u;\n};\n", rnd(4), rnd(4));
        for (int q = rnd(60); q--;) switch (rnd(6)) {
            case 0: { const unsigned u = rnd(16); o += (size_t)sprintf(t + o, "    r[%u] = rsx_tex[%u].Sample(rsx_samp[%u], (h[%u].xy + float2(1, %u)));\n", rnd(9), u, u, rnd(9), rnd(99)); break; }
            case 1: { const unsigned u = rnd(16); o += (size_t)sprintf(t + o, "    r[%u] = rsx_tex%u.Sample(rsx_samp[%u], input.tc%u.xy);\n", rnd(9), u, u, rnd(8)); break; }
            case 2: o += (size_t)sprintf(t + o, "    h[%u] = input.position.xyzw * input.positio;\n", rnd(9)); break;
            case 3: o += (size_t)sprintf(t + o, "    if (cc.x) {\n        return x;\n    }\n"); break;
            default: o += (size_t)sprintf(t + o, "    r[%u].xyzw = mad(r[%u], float4(%u,1,2,3), h[%u]);\n", rnd(9), rnd(9), rnd(100), rnd(9)); }
        o += (size_t)sprintf(t + o, rnd(10) ? "    return %s;\n}\n" : "%s", mrt ? "output" : "r[0]"); both(t);
    }
    printf("%ld made-up texts: the same byte for byte (%.1f ms the old way, %.1f ms now)\n", same, t_old, t_new); same = 0; t_old = t_new = 0;
    for (int i = 1; i < c; i++) { static char t[262144]; FILE* f = fopen(v[i], "rb"); if (!f) continue; const size_t k = fread(t, 1, sizeof t - 1, f); t[k] = 0; fclose(f); both(t); }
    if (same) printf("%ld real texts: the same byte for byte (%.1f us each the old way, %.1f us now)\n", same, 1e3 * t_old / same, 1e3 * t_new / same);
#endif
    (void)c; (void)v; puts("OK"); return 0;
}
