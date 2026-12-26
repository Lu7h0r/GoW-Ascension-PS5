/* trophy_record.c: see trophy_record.h. */
#include "trophy_record.h"
#include <string.h>

static uint32_t g32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t g64(const uint8_t* p) { return (uint64_t)g32(p) << 32 | g32(p + 4); }
static void p32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void p64(uint8_t* p, uint64_t v) { p32(p, (uint32_t)(v >> 32)); p32(p + 4, (uint32_t)v); }
static void bit(uint8_t* m, int i) { m[i / 8] |= (uint8_t)(1u << (i % 8)); }
static uint64_t ticks(uint64_t unix_s) { return (unix_s + 62135596800ull) * 1000000ull; }   /* microseconds since year 1 */

/* ---- SHA-256 (FIPS 180-4) ---- */
static uint32_t rr(uint32_t x, int n) { return x >> n | x << (32 - n); }
static void sha_block(uint32_t h[8], const uint8_t* p)
{
    static const uint32_t K[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
        0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
        0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
        0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
    uint32_t w[64], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], q = h[7];
    for (int i = 0; i < 16; i++) w[i] = g32(p + i * 4);
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (rr(w[i - 15], 7) ^ rr(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (rr(w[i - 2], 17) ^ rr(w[i - 2], 19) ^ w[i - 2] >> 10);
    for (int i = 0; i < 64; i++) {
        const uint32_t x = q + (rr(e, 6) ^ rr(e, 11) ^ rr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        const uint32_t y = (rr(a, 2) ^ rr(a, 13) ^ rr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        q = g; g = f; f = e; e = d + x; d = c; c = b; b = a; a = x + y;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += q;
}
void tr_sha256(const uint8_t* p, size_t n, uint8_t out[32])
{
    uint32_t h[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    uint8_t t[128] = { 0 };
    size_t i = 0;
    for (; i + 64 <= n; i += 64) sha_block(h, p + i);
    const size_t r = n - i, e = r < 56 ? 64 : 128;
    if (r) memcpy(t, p + i, r);
    t[r] = 0x80; p64(t + e - 8, (uint64_t)n * 8);
    for (i = 0; i < e; i += 64) sha_block(h, t + i);
    for (int k = 0; k < 8; k++) p32(out + k * 4, h[k]);
}

/* ---- the stream ---- */
static int any(const uint8_t* p, size_t n) { for (size_t i = 0; i < n; i++) if (p[i]) return 1; return 0; }
static const struct { uint32_t type, size; } SHAPE[9] = { { 1, 0x30 }, { 2, 0x60 }, { 0x100, 0x40 }, { 0x300, 0x480 }, { 0x400, 0x90 },
                                                         { 0x500, 0xC0 }, { 0x600, 0x1F0 }, { 0x700, 0xB0 }, { 0x800, 0x50 } };
/* record i of a type; NULL when there is none (the whole record is inside the stream) */
static const uint8_t* find(const uint8_t* s, size_t n, uint32_t type, uint32_t i, uint32_t* count)
{
    for (int k = 0; k < 9; k++) {
        const uint8_t* e = s + 0x30 + k * 0x20;
        if (g32(e) != type) continue;
        const uint64_t step = (uint64_t)g32(e + 4) + 0x10, off = g64(e + 16);
        if (count) *count = g32(e + 12);
        if (i >= g32(e + 12) || off > n || (uint64_t)(i + 1) * step > n - off) return NULL;
        return s + off + i * step;
    }
    return NULL;
}
static uint8_t* findw(uint8_t* s, size_t n, uint32_t type, uint32_t i) { return (uint8_t*)find(s, n, type, i, NULL); }

static int stream_ok(const uint8_t* s, size_t n)
{
    if (n < 0x190 || memcmp(s, "T2TD", 4) || g32(s + 8) != 9) return 0;
    for (int k = 0; k < 9; k++) {
        const uint8_t* e = s + 0x30 + k * 0x20;
        const uint32_t c = g32(e + 12);
        if (g32(e) != SHAPE[k].type || g32(e + 4) != SHAPE[k].size || !c || c > 1024 || (g64(e + 16) & 15) || g64(e + 16) < 0x150) return 0;
        for (uint32_t i = 0; i < c; i++) {
            const uint8_t* r = find(s, n, g32(e), i, NULL);
            if (!r || g32(r) != SHAPE[k].type || g32(r + 4) != SHAPE[k].size) return 0;
        }
    }
    uint32_t a = 0, b = 0;
    find(s, n, 0x500, 0, &a); find(s, n, 0x800, 0, &b);
    if (a != b) return 0;
    for (uint32_t i = 0; i < a; i++) if (g32(find(s, n, 0x500, i, NULL) + 0x10) != i || g32(find(s, n, 0x800, i, NULL) + 0x10) != i) return 0;
    return 1;
}

size_t tr_open(const uint8_t* f, size_t n, uint8_t* out, size_t cap)
{
    if (n < 0x40 + 0x420 || n > TR_MAX_FILE || memcmp(f, "T2PD", 4) || (n - 0x40) % 0x420) return 0;
    const size_t blocks = (n - 0x40) / 0x420;
    if (g32(f + 0x24) != blocks || blocks * 0x400 > cap) return 0;
    for (size_t i = 0; i < blocks; i++) {
        const uint8_t* b = f + 0x40 + i * 0x420;
        uint8_t h[32];
        tr_sha256(b, 0x400, h);
        if (memcmp(h, b + 0x400, 32) && any(b, 0x420)) return 0;   /* an empty block has zeros for its hash, or the hash of zeros */
        memcpy(out + i * 0x400, b, 0x400);
    }
    return stream_ok(out, blocks * 0x400) ? blocks * 0x400 : 0;
}

size_t tr_close(const uint8_t head[0x40], const uint8_t* s, size_t n, uint8_t* out, size_t cap)
{
    const size_t blocks = (n + 0x3FF) / 0x400;
    if (0x40 + blocks * 0x420 > cap) return 0;
    memcpy(out, head, 0x40);
    p32(out + 0x24, (uint32_t)blocks);
    for (size_t i = 0; i < blocks; i++) {
        uint8_t* b = out + 0x40 + i * 0x420;
        const size_t left = n - i * 0x400;
        memset(b, 0, 0x420);
        memcpy(b, s + i * 0x400, left < 0x400 ? left : 0x400);
        if (any(b, 0x400)) tr_sha256(b, 0x400, b + 0x400);
    }
    return 0x40 + blocks * 0x420;
}

static int set_name_ok(const char* s)   /* NPWRnnnnn_00 */
{
    if (strlen(s) != 12 || memcmp(s, "NPWR", 4) || memcmp(s + 9, "_00", 3)) return 0;
    for (int i = 4; i < 9; i++) if (s[i] < '0' || s[i] > '9') return 0;
    return 1;
}
static int list_ok(const tr_trophy* t, int count)
{
    if (count < 1 || count > TR_MAX_TROPHIES) return 0;
    for (int i = 0; i < count; i++) if (t[i].id != i || t[i].grade < 1 || t[i].grade > 4 || (t[i].grade == 1) != (i == 0)) return 0;
    return 1;
}

int tr_is_set(const uint8_t* s, size_t n, const char* set, const tr_trophy* t, int count)
{
    uint32_t c = 0;
    if (!set_name_ok(set) || !list_ok(t, count) || !stream_ok(s, n)) return 0;
    if (memcmp(find(s, n, 0x300, 0, NULL) + 0x10, set, 12) || !find(s, n, 0x500, 0, &c) || c != (uint32_t)count) return 0;
    for (int i = 0; i < count; i++) {
        const uint8_t* r = find(s, n, 0x500, (uint32_t)i, NULL);
        if (g32(r + 0x14) != (uint32_t)t[i].grade || g32(r + 0x18) != (uint32_t)(t[i].hidden != 0)) return 0;
    }
    return 1;
}

size_t tr_build(const uint8_t* d, size_t dn, const char* set, const uint8_t sha1[20], const tr_trophy* t, int count, uint64_t now, uint8_t* o, size_t cap)
{
    if (!set_name_ok(set) || !list_ok(t, count) || !stream_ok(d, dn)) return 0;
    uint32_t counts[9]; size_t off[9], pos = (size_t)g64(d + 0x30 + 16);   /* the first record follows the table */
    for (int k = 0; k < 9; k++) {
        const uint32_t ty = SHAPE[k].type;
        counts[k] = ty == 0x500 || ty == 0x800 ? (uint32_t)count : 1;
        off[k] = pos; pos += counts[k] * (size_t)(SHAPE[k].size + 0x10);
    }
    const size_t n = (pos + 0x3FF) / 0x400 * 0x400;
    if (n > cap || off[0] < 0x150) return 0;
    memset(o, 0, n);
    memcpy(o, d, off[0]);                                     /* the stream's head and its table */
    for (int k = 0; k < 9; k++) {
        uint8_t* e = o + 0x30 + k * 0x20;
        p32(e + 12, counts[k]); p64(e + 16, off[k]);
        for (uint32_t i = 0; i < counts[k]; i++) { uint8_t* r = o + off[k] + i * (size_t)(SHAPE[k].size + 0x10); p32(r, SHAPE[k].type); p32(r + 4, SHAPE[k].size); p32(r + 8, 0); }
    }
    const uint64_t T = ticks(now);
    uint64_t R = T;                                           /* registered: now, or with the first trophy when that was earlier */
    for (int i = 0; i < count; i++) if (t[i].unix_time && ticks(t[i].unix_time) < R) R = ticks(t[i].unix_time);
    uint8_t* r;
    memcpy(findw(o, n, 1, 0) + 0x10, find(d, dn, 1, 0, NULL) + 0x10, 0x30);
    r = findw(o, n, 2, 0);                                    /* times + the profile's account (+30 .. +50) */
    memcpy(r + 0x10, find(d, dn, 2, 0, NULL) + 0x10, 0x60);
    p64(r + 0x18, R); p64(r + 0x20, T); p64(r + 0x28, T);
    memcpy(findw(o, n, 0x100, 0) + 0x10, sha1, 20);
    r = findw(o, n, 0x300, 0);                                /* masks: +100 all, +180 hidden, +200 .. +380 the grades, +400 progress ones */
    memcpy(r + 0x20, find(d, dn, 0x300, 0, NULL) + 0x20, 0xA0);   /* the signature: ours has none of its own */
    memcpy(r + 0x10, set, 12); memcpy(r + 0xC0, set, 12);
    p32(r + 0xE0, 0x10000);                                   /* schemaVersion 1.00 */
    p32(r + 0xE4, 0x10000);                                   /* trophySetVersion 01.00 */
    p32(r + 0xE8, 1);                                         /* trophyDefinitionRevision, as in the set's tropconf.json */
    p32(r + 0xF0, 0x10001); p32(r + 0xF4, 1);                 /* the stats' schema 1.1 and revision */
    for (int i = 0; i < count; i++) {
        bit(r + 0x100, i);
        if (t[i].hidden) bit(r + 0x180, i);
        bit(r + 0x180 + 0x80 * t[i].grade, i);
        bit(findw(o, n, 0x400, 0) + 0x20, i);
        uint8_t* q = findw(o, n, 0x500, (uint32_t)i);
        p32(q + 0x10, (uint32_t)i); p32(q + 0x14, (uint32_t)t[i].grade); p32(q + 0x18, t[i].hidden != 0);
        p32(q + 0x20, i ? 0 : 0xFFFFFFFFu);                    /* its platinum */
        p32(q + 0x24, 0xFFFFFFFFu);                            /* its group: the base set */
        if (!i) for (int j = 1; j < count; j++) bit(q + 0x50, j);
        else {                                                 /* "counter (8 bytes, type 0x55) >= 1", unlocked by the game */
            p32(q + 0x30, 6); p32(q + 0x34, 4); p32(q + 0x38, 2);
            p32(q + 0x40, 0x55000000u); p32(q + 0x44, 8); p64(q + 0x48, 1);
        }
        p32(findw(o, n, 0x800, (uint32_t)i) + 0x10, (uint32_t)i);
    }
    r = findw(o, n, 0x600, 0);
    p64(r + 0x10, R); p64(r + 0x20, R); p64(r + 0x28, R);
    p64(r + 0x30, T); p64(r + 0x38, T);                       /* the set's data last looked at; +50 .. +60 last changed (the list's date) */
    p64(r + 0x50, R); p64(r + 0x58, R); p64(r + 0x60, R);
    return stream_ok(o, n) && tr_is_set(o, n, set, t, count) ? n : 0;
}

int tr_earn(uint8_t* s, size_t n, const tr_trophy* t, int count, uint64_t now)
{
    uint32_t c = 0; int fresh = 0; uint64_t last;
    if (!list_ok(t, count) || !stream_ok(s, n) || !find(s, n, 0x800, 0, &c) || c != (uint32_t)count) return -1;
    uint8_t *six = findw(s, n, 0x600, 0), *sev = findw(s, n, 0x700, 0), *two = findw(s, n, 2, 0);
    last = g64(six + 0x70);
    for (int i = 0; i < count; i++) {
        uint8_t* r = findw(s, n, 0x800, (uint32_t)i);
        if (!t[i].unix_time || g32(r + 0x14)) continue;
        const uint64_t T = ticks(t[i].unix_time);
        p32(r + 0x14, 1); p32(r + 0x18, 0x2000); p64(r + 0x20, T); p64(r + 0x30, T);
        if (i) memcpy(r + 0x40, findw(s, n, 0x500, (uint32_t)i) + 0x40, 0x10);   /* the counter's value */
        bit(six + 0x80, i); bit(sev + 0x40, i);
        if (T > last) last = T;
        fresh++;
    }
    if (fresh) {
        p64(six + 0x40, last); p64(six + 0x70, last); p64(sev + 0x20, last);
        for (int k = 0x50; k <= 0x60; k += 8) if (last > g64(six + k)) p64(six + k, last);
        const uint64_t T = ticks(now) > last ? ticks(now) : last;
        if (T > g64(two + 0x20)) { p64(two + 0x20, T); p64(two + 0x28, T); }
    }
    return fresh;
}

int tr_set_sha1(uint8_t* s, size_t n, const uint8_t sha1[20])
{
    if (!stream_ok(s, n)) return -1;
    uint8_t* r = findw(s, n, 0x100, 0);
    if (!memcmp(r + 0x10, sha1, 20)) return 0;
    memcpy(r + 0x10, sha1, 20);
    return 1;
}
