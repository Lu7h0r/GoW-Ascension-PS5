/* rsx_flash.inc -- v01.05, the flash catcher (the lab's "sw flash <level>", 0 off, the default; LD_FLASH=<level> from the start).
 *
 * For "something flickers for a moment": every picture the window shows is read back small (480 x 270). A block of 10 x 10 that
 * changes and is then what it was up to 11 frames ago had something else in it for a moment; a frame with six such blocks or more is
 * written as three pictures, <LD_FRAME_DUMP>/flash_<frame>_{0,1,2}.ppm (before, the odd one, after), with a line of what the renderer
 * did in each of the three. A camera cut or a moving camera does not count. Weapons, sparks and lightning do, so the pictures have to
 * be looked at (scripts/ps5/flash-top.py). Included by rsx_live_draw.c.
 *
 * Costs, while on: one copy of the window a frame on the GPU, ~2 MB read by a thread of its own. Frames it cannot take in time are
 * left out and counted. */
#define FL_W 480u
#define FL_H 270u
#define FL_RB 5
#define FL_HIST 12
#define FL_CTR 6
volatile int g_ld_flash = -1;
typedef struct { ID3D12Resource* rb; const u8* p; u32 w, h, pitch, frame; u64 fence; u32 c[FL_CTR]; volatile LONG state; } fl_rb_t;
static fl_rb_t s_fl_rb[FL_RB];
static struct { u8 px[FL_W * FL_H * 3]; u32 frame; u32 c[FL_CTR]; } s_fl_h[FL_HIST];
static volatile LONG s_fl_thread;
static unsigned s_fl_seq_w, s_fl_missed;
static u64 s_fl_events, s_fl_frames;

static u64 ld_fd_missing_total(void) { return s_fdw[1].lost_cap + s_fdw[1].lost_fail + s_fdw[1].park_fail + s_fdw[1].skips + s_fdw[1].perm; }
static void fl_ppm(const char* path, const u8* px)
{
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%u %u\n255\n", FL_W, FL_H);
    fwrite(px, 1, FL_W * FL_H * 3u, f);
    fclose(f);
}
static u32 fl_block(const u8* a, const u8* b, u32 x, u32 y)
{
    int r = 0, g_ = 0, bl = 0;
    for (u32 j = 0; j < 10; j++) { const u32 o = ((y + j) * FL_W + x) * 3u; for (u32 i = 0; i < 30; i += 3) { r += a[o + i] - b[o + i]; g_ += a[o + i + 1] - b[o + i + 1]; bl += a[o + i + 2] - b[o + i + 2]; } }
    return (u32)(abs(r) + abs(g_) + abs(bl));   /* 300 times the difference of the two mean colours: a shaking camera moves edges, not these */
}
/* A block that changed just now, from frame n - 1 to n, back to what it was k frames ago (its difference to that one is under a
 * quarter of the change): something else was there for k - 1 frames. The blocks are counted by k. */
static void fl_compare(unsigned n)
{
    const u32 level = (u32)g_ld_flash * 300u, cur = s_fl_h[n % FL_HIST].frame;
    const u8 *c = s_fl_h[n % FL_HIST].px, *b = s_fl_h[(n - 1u) % FL_HIST].px;
    if (s_fl_h[(n - 1u) % FL_HIST].frame + 1u != cur) return;   /* a frame between them was left out */
    u32 cnt[FL_HIST] = {0}, most[FL_HIST] = {0}, mx[FL_HIST] = {0}, my[FL_HIST] = {0};
    for (u32 y = 0; y < FL_H; y += 10) for (u32 x = 0; x < FL_W; x += 10) {
        const u32 d = fl_block(c, b, x, y);
        if (d < level) continue;
        for (u32 k = 2; k < FL_HIST && k <= n; k++) {
            const u32 i = (n - k) % FL_HIST;
            if (s_fl_h[i].frame + k != cur) break;
            if (fl_block(c, s_fl_h[i].px, x, y) * 4u > d) continue;
            cnt[k]++; if (d > most[k]) { most[k] = d; mx[k] = x; my[k] = y; }
            break;
        }
    }
    u32 k = 0;
    for (u32 q = 2; q < FL_HIST; q++) if (cnt[q] > cnt[k]) k = q;
    if (cnt[k] < 6u) return;
    s_fl_events++;
    const char* dir = getenv("LD_FRAME_DUMP");
    static u32 written, last, lastn;
    const u32 fb = cur - 1u;
    const int write = dir && written < 200u && (!last || fb - last > 6u || cnt[k] > 2u * lastn);
    fprintf(stderr, "[flash] frame %u: %u blocks of 1296 for %u frame%s, the most %u at %u,%u of 480x270%s", fb, cnt[k], k - 1u, k > 2u ? "s" : "", most[k] / 300u, mx[k], my[k], write ? " (written)" : "");
    for (u32 q = k; q <= k; q--) {
        const u32* w = s_fl_h[(n - q) % FL_HIST].c;
        if (q > 1u && q < k) continue;
        fprintf(stderr, " | %s draws %u, textures new %u changed %u back %u, missing draws %u, occl late %u", q == k ? "before:" : q ? "it:" : "after:", w[0], w[1], w[2], w[3], w[4], w[5]);
    }
    fprintf(stderr, "%c", 10);
    if (write) {
        char path[MAX_PATH * 2];
        for (int q = 0; q < 3; q++) { snprintf(path, sizeof path, "%s/flash_%06u_%d.ppm", dir, fb, q); fl_ppm(path, q == 0 ? s_fl_h[(n - k) % FL_HIST].px : q == 1 ? b : c); }
        written++; last = fb; lastn = cnt[k];
    }
}
static DWORD WINAPI fl_thread(LPVOID u)
{
    (void)u;
    unsigned r = 0, n = 0;
    for (;;) {
        fl_rb_t* q = &s_fl_rb[r % FL_RB];
        if (q->state != 1) { Sleep(g_ld_flash > 0 ? 2 : 50); continue; }
        if (g.fence->lpVtbl->GetCompletedValue(g.fence) < q->fence) { Sleep(1); continue; }
        u8* d = s_fl_h[n % FL_HIST].px;
        static u8 row[4096 * 4 + 64] __attribute__((aligned(16)));
        for (u32 y = 0; y < FL_H; y++) {
            const u8* s = q->p + (size_t)(y * q->h / FL_H) * q->pitch;
            const u32 bytes = (q->w > 4096u ? 4096u : q->w) * 4u;
            for (u32 i = 0; i < bytes; i += 16) _mm_store_si128((__m128i*)(row + i), _mm_stream_load_si128((__m128i*)(uintptr_t)(s + i)));
            for (u32 x = 0; x < FL_W; x++) {
                const u32 x0 = x * q->w / FL_W, x1 = (x + 1u) * q->w / FL_W, m = x1 > x0 ? x1 - x0 : 1u;
                u32 cr = 0, cg = 0, cb = 0;
                for (u32 k = 0; k < m; k++) { cr += row[(x0 + k) * 4]; cg += row[(x0 + k) * 4 + 1]; cb += row[(x0 + k) * 4 + 2]; }
                *d++ = (u8)(cr / m); *d++ = (u8)(cg / m); *d++ = (u8)(cb / m);
            }
        }
        s_fl_h[n % FL_HIST].frame = q->frame; memcpy(s_fl_h[n % FL_HIST].c, q->c, sizeof q->c);
        InterlockedExchange(&q->state, 0);
        r++; s_fl_frames++;
        if (n >= 2u && g_ld_flash > 0) fl_compare(n);
        n++;
    }
    return 0;
}
/* Present: bb is in PRESENT and holds what the window will show; the open list is flushed next. */
static void ld_flash_frame(ID3D12Resource* bb, u32 w, u32 h)
{
    if (g_ld_flash < 0) { const char* e = getenv("LD_FLASH"); g_ld_flash = e ? atoi(e) : 0; }
    static u64 p[FL_CTR];
    const u64 now[FL_CTR] = { g_ld_stats.groups_executed, g_lds_tex_new, g_lds_tex_chg, g_ld_tex_back_n, ld_fd_missing_total(), (u64)s_oc_wd_total };
    u32 dc[FL_CTR];
    for (int k = 0; k < FL_CTR; k++) { dc[k] = (u32)(now[k] - p[k]); p[k] = now[k]; }
    if (g_ld_flash <= 0) return;
    if (InterlockedCompareExchange(&s_fl_thread, 1, 0) == 0) {
        HANDLE t = CreateThread(NULL, 256u * 1024u, fl_thread, NULL, 0, NULL);
        if (t) CloseHandle(t);
    }
    fl_rb_t* q = &s_fl_rb[s_fl_seq_w % FL_RB];
    if (q->state != 0) { s_fl_missed++; return; }
    const u32 pitch = (w * 4u + 255u) & ~255u;
    if (!q->rb || q->w != w || q->h != h) {
        if (q->rb) { q->rb->lpVtbl->Unmap(q->rb, 0, NULL); q->rb->lpVtbl->Release(q->rb); q->rb = NULL; }
        D3D12_HEAP_PROPERTIES hp = {0}; hp.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC bd = {0};
        bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = (UINT64)pitch * h; bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1;
        bd.Format = DXGI_FORMAT_UNKNOWN; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(g.dev->lpVtbl->CreateCommittedResource(g.dev, &hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void**)&q->rb))) { q->rb = NULL; g_ld_flash = 0; return; }
        void* m = NULL;
        if (FAILED(q->rb->lpVtbl->Map(q->rb, 0, NULL, &m)) || !m) { q->rb->lpVtbl->Release(q->rb); q->rb = NULL; g_ld_flash = 0; return; }
        q->p = (const u8*)m; q->w = w; q->h = h; q->pitch = pitch;
        fprintf(stderr, "[flash] watching %ux%u pictures, level %d%c", w, h, g_ld_flash, 10);
    }
    D3D12_TEXTURE_COPY_LOCATION sl = {0}, dl = {0};
    sl.pResource = bb; sl.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dl.pResource = q->rb; dl.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dl.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM; dl.PlacedFootprint.Footprint.Width = w; dl.PlacedFootprint.Footprint.Height = h;
    dl.PlacedFootprint.Footprint.Depth = 1; dl.PlacedFootprint.Footprint.RowPitch = pitch;
    ld_pp_barrier(bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
    LD_CL(CopyTextureRegion, &dl, 0, 0, 0, &sl, NULL);
    ld_pp_barrier(bb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
    q->frame = g_ld_frames; q->fence = g.fence_value + 1u; memcpy(q->c, dc, sizeof dc);
    s_fl_seq_w++;
    InterlockedExchange(&q->state, 1);
}
