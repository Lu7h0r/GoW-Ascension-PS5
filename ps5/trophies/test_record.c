/* test_record.c (PC): test_record check <file>...            opens and closes real records, compares the bytes
 *                 test_record make <donor> <TROPHY.UCP> <set> <out> <now> <id:grade:hidden:time>...  a record as the console helper makes it
 *                 test_record earn <record> <set> <out> <now> <id:grade:hidden:time>... */
#include "trophy_record.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t F[TR_MAX_FILE + 1], S[TR_MAX_FILE], O[TR_MAX_FILE], R[TR_MAX_FILE + 4096], U[0x60];
static size_t rd(const char* p, uint8_t* b, size_t cap) { FILE* f = fopen(p, "rb"); size_t n = f ? fread(b, 1, cap, f) : 0; if (f) fclose(f); return n; }
static int wr(const char* p, const uint8_t* b, size_t n) { FILE* f = fopen(p, "wb"); if (!f) return 1; const size_t k = fwrite(b, 1, n, f); return fclose(f) || k != n; }
static int list(char** a, int n, tr_trophy* t) { for (int i = 0; i < n; i++) { unsigned long long x = 0; if (i >= TR_MAX_TROPHIES || sscanf(a[i], "%d:%d:%d:%llu", &t[i].id, &t[i].grade, &t[i].hidden, &x) != 4) return 0; t[i].unix_time = x; } return n; }
int main(int c, char** v)
{
    tr_trophy t[TR_MAX_TROPHIES] = { { 0 } };
    if (c > 2 && !strcmp(v[1], "check")) {
        int ok = 0, refused = 0;
        for (int i = 2; i < c; i++) {
            const size_t n = rd(v[i], F, sizeof F), s = tr_open(F, n, S, sizeof S), m = s ? tr_close(F, S, s, R, sizeof R) : 0;
            int d = 0; for (size_t k = 0; k < n && k < m; k++) d += F[k] != R[k];
            if (!s) { refused++; continue; }
            if (m != n || d > 32) { printf("%s: %d bytes differ\n", v[i], d); return 1; }
            ok++;
            /* every damaged byte must be refused */
            for (size_t k = 0x40; k < n; k += 97) { F[k] ^= 1; if (tr_open(F, n, S, sizeof S)) { printf("%s: damage at %zx not seen\n", v[i], k); return 1; } F[k] ^= 1; }
            for (size_t k = 0; k < n; k += 531) if (tr_open(F, k, S, sizeof S)) { printf("%s: cut at %zx not seen\n", v[i], k); return 1; }
        }
        printf("%d read and written back, %d refused\n", ok, refused); return 0;
    }
    const int make = c > 7 && !strcmp(v[1], "make"), earn = c > 6 && !strcmp(v[1], "earn"), a = make ? 7 : 6;
    if (!make && !earn) return 2;
    const int n = list(v + a, c - a, t); const char* set = v[make ? 4 : 3]; const char* out = v[make ? 5 : 4]; const uint64_t now = strtoull(v[make ? 6 : 5], 0, 10);
    const size_t fn = rd(v[2], F, sizeof F), sn = tr_open(F, fn, S, sizeof S);
    if (!sn || !n) { puts("refused: input"); return 3; }
    size_t on = sn; uint8_t* o = S;
    if (make) { if (rd(v[3], U, sizeof U) != sizeof U || !(on = tr_build(S, sn, set, U + 0x1C, t, n, now, O, sizeof O))) { puts("refused: build"); return 4; } o = O; }
    if (!tr_is_set(o, on, set, t, n)) { puts("refused: another set"); return 5; }
    const int k = tr_earn(o, on, t, n, now); if (k < 0) return 6;
    const size_t rn = tr_close(F, o, on, R, sizeof R); if (!rn || wr(out, R, rn)) return 7;
    printf("%d new\n", k); return 0;
}
