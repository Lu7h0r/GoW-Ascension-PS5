/* RenJob12's input for the replay host: the objects (48 bytes, into 0x38120 / 0x38150) and the instances (16 bytes,
 * into 0x38180 / 0x38380) a run loads come from those in the captured states, picked by their address; s_vary changes
 * them (1: moved and scaled a little, 2: also a word in 64 any bits). */
static uint8_t (*s_obj)[48], (*s_inst)[16]; static uint32_t s_nobj, s_ninst; static uint64_t s_seed; static int s_vary, s_spheres, s_aim;
static uint32_t pool_hash(uint32_t a, uint32_t b) { uint64_t x = ((uint64_t)a << 32 | b) ^ s_seed * 0x9E3779B97F4A7C15ull; x ^= x >> 31; x *= 0xBF58476D1CE4E5B9ull; x ^= x >> 29; x *= 0x94D049BB133111EBull; return (uint32_t)(x >> 32); }
static void pool_open(const char* dir)
{
    static const int ids[] = { 49, 50, 52, 53, 56, 57, 58, 59, 62, 63, 64 };
    s_obj = malloc(48 * 1024); s_inst = malloc(16 * 65536);
    for (unsigned k = 0; k < sizeof ids / sizeof ids[0]; k++) {
        rj_file f = rj_open(dir, ids[k]);
        for (long i = 0; i < f.n; i++) {
            const uint8_t* ls = rj_ls(&f, i);
            for (int o = 0; o < 2; o++) memcpy(s_obj[s_nobj++], ls + 0x38120 + 48 * o, 48);
            for (int o = 0; o < 64; o++) {
                const uint8_t* p = ls + 0x38180 + 16 * o; const uint32_t x = __builtin_bswap32(*(uint32_t*)p) >> 23 & 255;
                if (x >= 0x7D && x < 0x90) continue;       /* a sphere: another use of the same place */
                memcpy(s_inst[s_ninst++], p, 16);
            }
        }
        free(f.p);
    }
}
static int pool_bring(spu_context* c, uint32_t lsa, uint32_t n, uint32_t ea)
{
    if (n == 48 && (lsa == 0x38120 || lsa == 0x38150)) {
        memcpy(c->ls + lsa, s_obj[pool_hash(ea, 1) % s_nobj], 48);
        if (s_aim && pool_hash(ea, 11) % 100 < (uint32_t)s_aim) {   /* inside or near the view's box (r106, r105): back through the view's matrix */
            const uint32_t fr = (c->gpr[1]._u32[0] >= 0x3E960 ? 0x3E960 : 0x3E960) + 0xE0; float q[3], t[3];
            for (int k = 0; k < 3; k++) {
                const float lo = ff(c->gpr[106]._u32[k]), hi = ff(c->gpr[105]._u32[k]), u = (pool_hash(ea, 12 + k) & 0xFFFF) / 65536.0f;
                q[k] = lo + (hi - lo) * (1.2f * u - 0.1f) - ff(ls_r(c, fr + 0x30 + 4 * k));
            }
            for (int k = 0; k < 3; k++) t[k] = q[0] * ff(ls_r(c, fr + 16 * k)) + q[1] * ff(ls_r(c, fr + 16 * k + 4)) + q[2] * ff(ls_r(c, fr + 16 * k + 8));
            for (int k = 0; k < 3; k++) ls_w(c, lsa + 4 * k, fb(t[k]));
            ls_w(c, lsa + 12, fb(0.1f + (pool_hash(ea, 15) & 0xFFFF) / 8192.0f));
        } else if (s_vary) for (int w = 0; w < 4; w++) {
            const uint32_t h = pool_hash(ea, 16 + w); float v = ff(ls_r(c, lsa + 4 * w));
            if (s_vary > 1 && h % 256 == 0) ls_w(c, lsa + 4 * w, pool_hash(ea, 32 + w)); else ls_w(c, lsa + 4 * w, fb(v * (1.0f + ((float)(h >> 12) - 524288.0f) / 524288.0f * 0.02f)));
        }
        return 1;
    }
    if (lsa >= 0x38180 && lsa + n <= 0x38580) {
        for (uint32_t i = 0; i < n; i += 16) {
            const uint32_t a = ea + i; memcpy(c->ls + lsa + i, s_inst[pool_hash(a, 2) % s_ninst], 16);
            if (s_spheres) for (int w = 0; w < 4; w++) ls_w(c, lsa + i + 4 * w, w == 0 ? fb(60 + (pool_hash(a, 3) & 0xFFFF) / 1000.0f) : w == 1 ? fb(380 + (pool_hash(a, 4) & 0xFFFF) / 1000.0f) : w == 2 ? fb(350 + (pool_hash(a, 5) & 0xFFFF) / 1000.0f) : (fb((pool_hash(a, 6) & 0xFFFF) / 20000.0f) & ~3u) | (pool_hash(a, 7) & 3));
            if (s_vary > 1 && pool_hash(a, 8) % 64 == 0) ls_w(c, lsa + i + 4 * (pool_hash(a, 9) & 3), pool_hash(a, 10));
        }
        return 1;
    }
    return 0;
}
