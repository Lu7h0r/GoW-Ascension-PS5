#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "ps3emu/ps3types.h"
/* LD_FXC_REGS (default on; =0 off): the text fxc compiles for a PIXEL shader
 * keeps the fragment program's registers in plain variables (r[5] -> r_5)
 * instead of the decompiler's local arrays (float4 r[48]; float4 h[48];):
 * fxc spends a quarter of its time promoting those arrays to registers. The
 * code it makes is the same (identical disassembly for N of N texts of the
 * 0117 ship set, t\pso\fxc_regs.c). As with LD_VS_STRICT's text, the caches
 * and recipes still key by the text the decompiler wrote. Only when every
 * index into an array is a literal; NULL: the text as it is. */
static int ld_fx_id(char c)
{
    return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
typedef struct {
    const char* name; u32 nlen, n, init_len;
    const char* init;            /* the init loop's value, else (float4)0 */
    u32 decl_at, decl_len;       /* "float4 NAME[N];" */
    u8 used[64];
} ld_fxa_t;
typedef struct { u32 at, len; } ld_fxspan_t;
static char* ld_fxc_regs_text(const char* src, u32 len)
{
    const char* m = strstr(src, " main(");
    const char* body = m ? strchr(m, '{') : NULL;
    if (!body) return NULL;
    const u32 b0 = (u32)(body - src);
    ld_fxa_t a[8];
    int na = 0;
    /* the arrays: "float4 NAME[N];" in main */
    for (const char* p = body; (p = strstr(p, "float4 ")) != NULL; p += 7) {
        if (ld_fx_id(p[-1])) continue;
        const char* q = p + 7;
        const char* n0 = q;
        while (ld_fx_id(*q)) q++;
        if (q == n0 || *q != '[') continue;
        const char* d0 = q + 1;
        const char* d = d0;
        while (*d >= '0' && *d <= '9') d++;
        if (d == d0 || d[0] != ']' || d[1] != ';') continue;
        if (na == 8) return NULL;
        ld_fxa_t* x = &a[na++];
        memset(x, 0, sizeof *x);
        x->name = n0; x->nlen = (u32)(q - n0); x->n = (u32)atoi(d0);
        if (!x->n || x->n > 64) return NULL;
        x->init = "(float4)0"; x->init_len = 9;
        x->decl_at = (u32)(p - src); x->decl_len = (u32)(d + 2 - p);
    }
    if (!na) return NULL;
    /* their init loops: [unroll] for (int V = 0; V < N; V++) { A[V] = X; B[V] = Y; }  (or one A[V]=X;) */
    ld_fxspan_t loops[8];
    int nl = 0;
    for (const char* p = body; (p = strstr(p, "[unroll] for (int ")) != NULL; ) {
        const char* q = p + 18;
        const char* v0 = q;
        while (ld_fx_id(*q)) q++;
        const u32 vl = (u32)(q - v0);
        if (!vl) return NULL;
        /* the header, spaces optional: = 0; V < N; V++) */
        char want[3][24];
        snprintf(want[0], sizeof want[0], "=0;%.*s<", (int)vl, v0);
        snprintf(want[1], sizeof want[1], ";%.*s++)", (int)vl, v0);
        char hdr[96]; u32 hl = 0;
        const char* h = q;
        while (*h && *h != ')' && hl + 1 < sizeof hdr) { if (*h != ' ') hdr[hl++] = *h; h++; }
        if (*h != ')') return NULL;
        hdr[hl++] = ')'; hdr[hl] = 0;
        if (strncmp(hdr, want[0], strlen(want[0])) != 0) return NULL;
        const char* np = hdr + strlen(want[0]);
        while (*np >= '0' && *np <= '9') np++;
        if (strcmp(np, want[1]) != 0) return NULL;
        const char* s = h + 1;
        while (*s == ' ') s++;
        const char* e;
        if (*s == '{') { e = strchr(s, '}'); if (!e) return NULL; e++; s++; }
        else { e = strchr(s, ';'); if (!e) return NULL; e++; }
        /* every statement: NAME[V] = INIT; with NAME one of the arrays */
        for (const char* t = s; t < e; ) {
            while (t < e && (*t == ' ' || *t == '}')) t++;
            if (t >= e) break;
            const char* i0 = t;
            while (ld_fx_id(*t)) t++;
            ld_fxa_t* x = NULL;
            for (int k = 0; k < na; k++)
                if (a[k].nlen == (u32)(t - i0) && !memcmp(a[k].name, i0, a[k].nlen)) x = &a[k];
            if (!x || *t != '[' || strncmp(t + 1, v0, vl) != 0 || t[1 + vl] != ']') return NULL;
            t += 2 + vl;
            while (*t == ' ') t++;
            if (*t != '=') return NULL;
            t++;
            while (*t == ' ') t++;
            const char* semi = strchr(t, ';');
            if (!semi || semi >= e) return NULL;
            x->init = t; x->init_len = (u32)(semi - t);
            while (x->init_len && x->init[x->init_len - 1] == ' ') x->init_len--;
            t = semi + 1;
        }
        if (nl == 8) return NULL;
        loops[nl].at = (u32)(p - src); loops[nl].len = (u32)(e - p); nl++;
        p = e;
    }
    /* every use: NAME[digits] (not a member, not in a declaration or a loop) */
    for (const char* p = body; *p; ) {
        const u32 at = (u32)(p - src);
        int skip = 0;
        for (int k = 0; k < na; k++) if (at == a[k].decl_at) { p += a[k].decl_len; skip = 1; }
        for (int k = 0; k < nl; k++) if (at == loops[k].at) { p += loops[k].len; skip = 1; }
        if (skip) continue;
        if (!ld_fx_id(*p)) { p++; continue; }
        const char* i0 = p;
        while (ld_fx_id(*p)) p++;
        if (*p != '[' || (i0 > src && i0[-1] == '.')) continue;
        for (int k = 0; k < na; k++) {
            if (a[k].nlen != (u32)(p - i0) || memcmp(a[k].name, i0, a[k].nlen)) continue;
            const char* d = p + 1;
            u32 idx = 0;
            if (*d < '0' || *d > '9') return NULL;   /* an index that is not a literal */
            while (*d >= '0' && *d <= '9') idx = idx * 10u + (u32)(*d++ - '0');
            if (*d != ']' || idx >= a[k].n) return NULL;
            a[k].used[idx] = 1;
        }
    }
    /* the new text */
    size_t cap = (size_t)len + 1024u;
    for (int k = 0; k < na; k++) cap += (size_t)a[k].n * (a[k].nlen + a[k].init_len + 8u);
    char* out = (char*)malloc(cap);
    if (!out) return NULL;
    size_t o = (size_t)b0;
    memcpy(out, src, b0);
    for (const char* p = body; *p; ) {
        const u32 at = (u32)(p - src);
        int done = 0;
        for (int k = 0; k < na && !done; k++)
            if (at == a[k].decl_at) {
                int any = 0;
                o += (size_t)sprintf(out + o, "float4 ");
                for (u32 i = 0; i < a[k].n; i++) {
                    if (!a[k].used[i]) continue;
                    o += (size_t)sprintf(out + o, "%s%.*s_%u = %.*s", any ? ", " : "", (int)a[k].nlen, a[k].name, i,
                                         (int)a[k].init_len, a[k].init);
                    any = 1;
                }
                if (!any) o += (size_t)sprintf(out + o, "%.*s__none = (float4)0", (int)a[k].nlen, a[k].name);
                out[o++] = ';';
                p += a[k].decl_len; done = 1;
            }
        for (int k = 0; k < nl && !done; k++)
            if (at == loops[k].at) { p += loops[k].len; done = 1; }
        if (done) continue;
        if (!ld_fx_id(*p)) { out[o++] = *p++; continue; }
        const char* i0 = p;
        while (ld_fx_id(*p)) p++;
        int ren = 0;
        if (*p == '[' && !(i0 > src && i0[-1] == '.'))
            for (int k = 0; k < na && !ren; k++)
                if (a[k].nlen == (u32)(p - i0) && !memcmp(a[k].name, i0, a[k].nlen)) {
                    memcpy(out + o, i0, a[k].nlen); o += a[k].nlen;
                    out[o++] = '_';
                    p++;
                    while (*p >= '0' && *p <= '9') out[o++] = *p++;
                    p++;   /* ']' */
                    ren = 1;
                }
        if (!ren) { memcpy(out + o, i0, (size_t)(p - i0)); o += (size_t)(p - i0); }
        if (o + 256u > cap) { free(out); return NULL; }
    }
    out[o] = 0;
    return out;
}
char* regs_text(const char* s, u32 n) { return ld_fxc_regs_text(s, n); } void regs_free(void* p) { free(p); }
unsigned long long fnv(const unsigned char* p, unsigned n, int back) { unsigned long long h = 0xcbf29ce484222325ull; for (unsigned i = 0; i < n; i++) { h ^= back ? p[n - 1 - i] : p[i]; h *= 0x100000001b3ull; } return h; }
static char* ld_vs_precise_text(const char* src, u32 len)
{
    static const char* const from[2] = { "    float4 r[32]; float4 o[16];\n", "    float4 _p = o[0];\n" };
    static const char* const to[2] = { "    precise float4 r[32]; precise float4 o[16];\n", "    precise float4 _p = o[0];\n" };
    const char* at[2];
    for (int i = 0; i < 2; i++) if (!(at[i] = strstr(src, from[i]))) return NULL;
    if (at[1] < at[0]) return NULL;
    char* out = (char*)malloc(len + 32u);
    if (!out) return NULL;
    size_t n = 0;
    const char* p = src;
    for (int i = 0; i < 2; i++) {
        memcpy(out + n, p, (size_t)(at[i] - p)); n += (size_t)(at[i] - p);
        const size_t tl = strlen(to[i]);
        memcpy(out + n, to[i], tl); n += tl;
        p = at[i] + strlen(from[i]);
    }
    const size_t rest = (size_t)(src + len - p);
    memcpy(out + n, p, rest); n += rest;
    out[n] = 0;
    return out;
}
char* vs_precise(const char* s, u32 n) { return ld_vs_precise_text(s, n); }
