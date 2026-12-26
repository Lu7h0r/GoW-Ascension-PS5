/* The PS5 (__PROSPERO__): AMD FSR 3 frame generation and FSR 1, in place of rsx_fsr3.h (AMD's Windows DLLs) and
 * rsx_fsr3_ps4.h (nothing). Included once by rsx_live_draw.c. The same s_fsr3 state and entry points the renderer
 * and the in-game menu use (rsx_fsr3_ps4.h's struct, which keeps AMD's types as void*, and some fields of the PS5's);
 * the portable parts -- the scene camera's pose, the depth snapshot, the camera-motion pass, the moving objects'
 * velocity target, the frame bookkeeping -- are rsx_fsr3.h's (ar-fsr), copied here. What is new:
 *
 *   - frame generation runs in the PS5's swap chain (the God of War project's ps5/gpu/ps5_d3d12.c + ps5_fg.cpp:
 *     AMD FidelityFX SDK 2.4.0's frame interpolation and optical flow, MIT, from third_party/ffx, on its Vulkan
 *     backend, on vkd3d's own VkDevice and queue). Before each Present this file hands it the frame's camera, the
 *     depth and the camera motion (ps5_d3d12_fg_next); the depth and motion targets are the swap chain's images,
 *     wrapped by vkd3d (ps5_d3d12_fg_texture), so the Vulkan side reads what the D3D12 pass wrote;
 *   - FSR 1: the back buffers at the display's size (PS5_FSR1 / LD_UPSCALER=fsr1 at start), and EASU in the
 *     present pass where it enlarges (rsx_fsr1_ps5.h), the present pass's RCAS after it;
 *   - v00.92: FSR 3 anti-aliasing (PS5_FSR3_AA=1): FSR 3's upscaler with the render size equal to the output's
 *     (AMD's "native AA"; ps5/gpu/ps5_fg.cpp ps5_aa_*) in place of SMAA. The scene's draws through the camera are
 *     moved by a sub-pixel Halton(2,3) offset each frame (fsr3_jitter_for_draw, as rsx_fsr3.h's), the scene is
 *     copied into our colour image, and SetMarker on the frame's own list makes vkd3d hand ps5_d3d12.c that list's
 *     Vulkan command buffer (vkd3d_gowa_set_external_record): AMD's passes run right there, before the present
 *     pass, on the depth and camera motion frame generation uses (and the moving objects' own with FSR3_OBJECTS);
 *   - the quick menu's upscaler hook (LD_UPSCALER_API, rsx_ingame_menu.h): "off", "fsr1", "fsr3fg", "fsr3fg3"
 *     (40 -> 120: two generated frames a real frame, at a third and two thirds of the way; the swap chain holds the
 *     game to a real frame every three refreshes).
 *
 * Switches (environment, env.txt):
 *   LD_UPSCALER=off|fsr1|fsr3fg|fsr3fg3   the quick menu's saved choice at start (the same as the switches below)
 *   PS5_FSR3_FG=1      frame generation from the start (default 0 = off; the quick menu switches it while playing).
 *                      Needs the 120 Hz display mode (the title built with GOWA_PS5_HFR=1 and a TV that takes 120 Hz at
 *                      the console's output); PS5_FSR3_FG=1 on a 60 Hz display still runs it (a test: the display holds
 *                      the game to 30 real frames a second then).
 *   PS5_FSR3_FG_DEBUG=1|2|3|4  FSR's debug view in the generated frames (1), its tear lines (2), both (3), reset marks (4)
 *   PS5_FSR3_FG_FLOOR=<fps>    (default 25; 0 none) generation pauses while the game is below it (1.5 s windows)
 *   FSR3_OBJECTS=1     moving objects' own motion from the title's motion-blur velocity draws (as on the PC; needs the
 *                      "Disable Motion Blur" patch OFF). Without it only the camera's motion is known: FSR's optical
 *                      flow covers the rest as well as it can.
 *   FSR3_FG_CAMERA=0   no scene camera (no generation then: the PS5 has no other motion source)
 *   LD_FSR=0|aa        v00.93: the quick menu's "AMD FSR 3.1" row (settings.ini fsr=): aa = FSR 3 anti-aliasing from
 *                      the start, as PS5_FSR3_AA=1; the row switches it while playing (not with frame generation)
 *   PS5_FSR3_AA=1      v00.92: FSR 3 anti-aliasing from the start (needs the render size = the back buffers'; best
 *                      with FSR3_OBJECTS=1 and the "Disable Motion Blur" patch off: moving objects' own motion)
 *   PS5_FSR3_AA_SHARP=<0..1>   FSR's own RCAS on its output (default 0: the present pass's sharpening applies)
 *   PS5_FSR3_AA_JITTER=0       no sub-pixel jitter (a test: FSR then only blends frames, no detail gained)
 *   PS5_FSR3_AA_DEBUG=1        FSR's debug view in place of the picture (motion, masks)
 *   PS5_FSR3_AA_CHECK=1        AMD's checks of the dispatch's values, their messages in the log
 *   PS5_FSR1=1         FSR 1 from the start (the back buffers at the display's size)
 *   PS5_FSR1_SHARP=<0..100>  RCAS strength under FSR 1 when LD_SHARPEN is 0 (default 90 = AMD's 0.2 stops)
 *   PS5_PP_MS=1 (or FSR3_PP_MS=1)  the present section's GPU time (EASU + RCAS + overlay) every 10 s: "[pp-ms]"
 * The swap chain's own switches (PS5_FSR3_FG_PACE, _LEAD_US, _SHOW, _SPIN_US, PS5_REFRESH): ps5/gpu/ps5_d3d12.h.
 *
 * rsx_fsr3.h's notice: the idea and the measurements behind the PC's frame generation come from Ascension-R's FSR 3.1
 * plan (https://github.com/rigaz29/Ascension-R), Copyright (c) 2026 Ryan Bagas, MIT License (the full text is in
 * rsx_fsr3.h); no code of theirs is in this file. */
#ifndef RSX_FSR3_H
#define RSX_FSR3_H
#include <stdbool.h>
#include <wchar.h>
#include <wctype.h>

#define FSR3_LISTS 3
static struct {
    int want;                     /* frame generation asked for at start */
    int on;                       /* frame generation's machinery on (the scene camera, motion, generation) */
    HMODULE dll;
    void *Create, *Destroy, *Configure;
    void *Query, *Dispatch;
    void *sc_ctx, *fg_ctx;
    void* proxy;
    ID3D12Device* dev; ID3D12CommandQueue* q;
    ID3D12CommandAllocator* alloc[FSR3_LISTS]; ID3D12GraphicsCommandList* list;
    ID3D12Fence* fence; HANDLE ev; unsigned long long fv[FSR3_LISTS], fnext; unsigned ai;
    ID3D12Resource* depth; ID3D12Resource* mv;     /* R32_FLOAT (0 near), R16G16_FLOAT pixels: the swap chain's images */
    unsigned w, h;                                 /* the back buffers' size */
    unsigned long long frame_id, last_us, win_us;
    int was_enabled;
    unsigned win_game, win_gen, win_off, fails;
    int cam_on;
    int have;
    double m[16], mprev[16];
    int have_prev;
    float s[3], t[3];
    float hx, hy;
    unsigned dw, dh;
    ID3D12Resource* rawdepth;
    ID3D12RootSignature* rs; ID3D12PipelineState* pso; ID3D12DescriptorHeap* heap;
    int cs_failed;
    unsigned win_scene, resets;
    float near_, far_, fovy, pos[3], up[3], right[3], fwd[3];
    int obj_on;
    ID3D12Resource* vel; ID3D12DescriptorHeap* vel_rtv; unsigned vel_w, vel_h;
    unsigned long long vel_stamp;
    int vel_have;
    float c466y;
    unsigned win_vel_draws, win_vel_skip;
    unsigned win_vel_noreuse;
    unsigned obj_seen, novel_scene;
    float floor_fps; int below; unsigned long long fl_us; unsigned fl_n, fl_low; unsigned win_floor;
    unsigned fl_trips; int fl_stuck;
    int scale_want, scale_on, native;
    void* up_ctx;
    ID3D12Resource* upout;
    int phases, jit_index, jit_advance;
    float jx, jy, cap_jx, cap_jy;
    unsigned long long mv_stamp, cam_stamp, up_last_us;
    int cam_reset, up_prev_ok;
    unsigned win_up, win_up_skip;
    int user_off, menu_hold;
    int live_init;
    double fg_cap, user_cap;
    unsigned long long tot_gen, tot_off, tot_up, tot_vel;
    unsigned long long dec_stamp; int dec_enable, dec_game, dec_hold;
    ID3D12Resource* ui_res; unsigned long long ui_stamp; int ui_reg, ui_fail;
    /* the PS5's */
    int ps5_setup;                /* 1 made (textures, lists, the swap chain asked), -1 failed */
    unsigned debug_flags;         /* PS5_FSR3_FG_DEBUG: ps5_fg.h's PS5_FG_* */
    unsigned win_notready;        /* frames that would have had generation, the swap chain's contexts not ready yet */
    int ps5_common;               /* v00.92: 1 the depth/motion targets, lists and camera pass made (both effects), -1 failed */
    int aa_state;                 /* v00.92: FSR 3 anti-aliasing: 1 on, -1 could not start */
    ID3D12Resource* aa_in;        /* the scene's copy FSR reads (R8G8B8A8, NON_PIXEL_SHADER_RESOURCE at rest) */
    int aa_jitter;                /* PS5_FSR3_AA_JITTER (1) */
    unsigned aa_flags;            /* PS5_FSR3_AA_DEBUG: FSR's debug view */
    float aa_sharp;               /* PS5_FSR3_AA_SHARP */
    unsigned long long aa_win_us; unsigned aa_win_frames, aa_win_fail, aa_fails;
    unsigned long long aa_failed_seen, aa_marker_us;   /* the swap chain's failures seen; time in SetMarker */
} s_fsr3;
#define FSR3_VEL_NONE 30000.0f

/* ps5/gpu/ps5_d3d12.h's frame-generation calls (keep the struct in step with it) */
typedef struct {
    unsigned size;
    int enable;
    int reset;
    float dt_ms;
    float cam_near, cam_far, fovy;
    float cam_pos[3], cam_up[3], cam_right[3], cam_fwd[3];
    void* depth;
    void* motion;
    unsigned flags;
    int multi;                    /* 3: two generated frames a real frame (40 -> 120); 0: one */
} ps5_d3d12_fg_inputs_t;
int ps5_d3d12_fg_status(unsigned* refresh_millihz, unsigned* images);
int ps5_d3d12_fg_prepare(unsigned w, unsigned h);
void ps5_d3d12_fg_next(const ps5_d3d12_fg_inputs_t* in);
HRESULT ps5_d3d12_fg_texture(ID3D12Device* device, unsigned w, unsigned h, DXGI_FORMAT format, ID3D12Resource** out);
int ps5_d3d12_display_mode(ID3D12Device* device, unsigned* w, unsigned* h, unsigned* refresh_millihz);
/* v00.92: FSR 3 anti-aliasing (ps5_d3d12.h ps5_d3d12_aa_*; keep the struct in step with it) */
#define PS5_D3D12_AA_MARKER 0x46535233u
typedef struct {
    unsigned size;
    void* color;                  /* ps5_d3d12_fg_texture R8G8B8A8_UNORM, NON_PIXEL_SHADER_RESOURCE */
    void* depth;                  /* R32_FLOAT, NON_PIXEL_SHADER_RESOURCE */
    void* motion;                 /* R16G16_FLOAT, NON_PIXEL_SHADER_RESOURCE */
    void* output;                 /* R8G8B8A8_UNORM, UNORDERED_ACCESS */
    unsigned width, height;
    float jitter_x, jitter_y;
    float dt_ms, cam_near, cam_far, fovy;
    float sharpness;
    int reset;
    unsigned flags;
    int* result;                  /* NULL: the marker is recorded on the split recorder's thread */
} ps5_d3d12_aa_inputs_t;
int ps5_d3d12_aa_prepare(unsigned w, unsigned h);
unsigned long long ps5_d3d12_aa_failures(void);

/* FSR 1 (rsx_fsr1_ps5.h reads these): the back buffers are at the display's size (fsr1_bb: EASU can run), FSR 1 is
 * the upscaler now (fsr1_live). */
static struct {
    int read;                     /* the start-up switches read */
    int fsr1_boot, fg_boot;       /* asked for at start (LD_UPSCALER, PS5_FSR1, PS5_FSR3_FG) */
    int fsr1_bb;                  /* the swap chain was made at the display's size for FSR 1 */
    volatile int fsr1_live;       /* EASU in the present pass */
    int fsr1_moot;                /* v00.94: the render is not below the display: nothing for EASU to enlarge, so
                                     "fsr1" and "off" are the same picture (the menu takes either live) */
    int fsr1_sel;                 /* v00.94: with fsr1_moot, the one chosen (1 fsr1, 0 off) */
    unsigned disp_w, disp_h, disp_mhz;
    volatile long req;            /* rsx_upscaler_request: 0 none, 1 off, 2 fsr1, 3 fsr3fg, 4 fsr3fg3 */
    int fg_multi;                 /* 3: frame generation 40 -> 120 ("fsr3fg3"); 0: one generated frame ("fsr3fg") */
    char why[160];
} s_ps5up;

static unsigned long long fsr3_now_us(void)
{
    static LARGE_INTEGER f; LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (unsigned long long)((double)c.QuadPart * 1e6 / (double)f.QuadPart);
}

static int fsr3_env_on(const char* n) { const char* e = getenv(n); return e && e[0] && e[0] != '0'; }

int ascension_patch_on(const char* name);
static int fsr3_patch(const char* name, const char* text)
{
    const int r = ascension_patch_on(name);
    if (r >= 0) return r;
    const char* pt = getenv("PS3_PATCHES");
    return pt && strstr(pt, text) ? 1 : 0;
}

/* The start-up choice: LD_UPSCALER (the quick menu's) or the switches. */
static void ps5up_read(void)
{
    if (s_ps5up.read) return;
    s_ps5up.read = 1;
    const char* u = getenv("LD_UPSCALER");
    s_ps5up.fsr1_boot = fsr3_env_on("PS5_FSR1") || (u && !strcmp(u, "fsr1"));
    s_ps5up.fg_boot = fsr3_env_on("PS5_FSR3_FG") || (u && (!strcmp(u, "fsr3fg") || !strcmp(u, "fsr3fg3")));
    s_ps5up.fg_multi = u && !strcmp(u, "fsr3fg3") ? 3 : 0;
    const char* d = getenv("PS5_FSR3_FG_DEBUG");
    const int dbg = d ? atoi(d) : 0;
    s_fsr3.debug_flags = (dbg == 1 || dbg == 3 ? 1u : 0u) | (dbg == 2 || dbg == 3 ? 2u : 0u) | (dbg == 4 ? 4u : 0u);
    { const char* e = getenv("PS5_FSR3_FG_FLOOR"); s_fsr3.floor_fps = e ? (float)atof(e) : 25.0f; }
}

static int fsr3_dll_load(void) { return 0; }   /* no AMD DLLs on the PS5 (the PC menu's anti-aliasing: not offered;
                                                  the PS5's own: PS5_FSR3_AA, fsr3_aa_setup) */
/* Frame generation asked for at start (scale_want stays 0: FSR 3's upscaler is not on the PS5). */
static int fsr3_fg_load(void)
{
    ps5up_read();
    s_fsr3.want = s_ps5up.fg_boot;
    return s_fsr3.want;
}

/* PS5 FSR 1: the swap chain's size (before it is made): the display's when FSR 1 starts with the game and the render
 * is smaller. Called by rsx_live_draw.c's swap chain setup. */
static void ps5_upscaler_swapchain_size(ID3D12Device* dev, UINT* w, UINT* h)
{
    ps5up_read();
    unsigned dw = 0, dh = 0, mhz = 0;
    if (!ps5_d3d12_display_mode(dev, &dw, &dh, &mhz)) return;
    s_ps5up.disp_w = dw; s_ps5up.disp_h = dh; s_ps5up.disp_mhz = mhz;
    s_ps5up.fsr1_moot = dw <= *w && dh <= *h;   /* v00.94 */
    s_ps5up.fsr1_sel = s_ps5up.fsr1_boot;
    if (!s_ps5up.fsr1_boot) return;
    if (dw <= *w && dh <= *h) {
        fprintf(stderr, "[fsr1] off: the render (%ux%u) is not below the display (%ux%u); RCAS as before\n", *w, *h, dw, dh);
        return;
    }
    fprintf(stderr, "[fsr1] FSR 1 on: back buffers %ux%u (the display) for a %ux%u render: EASU upscaling + RCAS\n",
            dw, dh, *w, *h);
    *w = dw; *h = dh;
    s_ps5up.fsr1_bb = 1;
    s_ps5up.fsr1_live = 1;
}

/* rsx_fsr1_ps5.h (included later, beside the present pass): a request from another thread, at the next Present */
static void ps5_upscaler_frame(void);

/* ---- the scene camera's motion (rsx_fsr3.h af-1, copied) --------------------------------------------------------- */
static ID3D12Resource* fsr3_tex(ID3D12Device* dev, unsigned w, unsigned h, DXGI_FORMAT f, const wchar_t* name)
{
    D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd; memset(&rd, 0, sizeof rd);
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width = w; rd.Height = h; rd.DepthOrArraySize = 1;
    rd.MipLevels = 1; rd.Format = f; rd.SampleDesc.Count = 1; rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ID3D12Resource* r = NULL;
    if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, NULL, &IID_ID3D12Resource, (void**)&r))) return NULL;
    r->lpVtbl->SetName(r, name);
    return r;
}

static int fsr3_inv4(const double* m, double* o)   /* general 4x4 inverse, row-major; 0 when singular */
{
    double inv[16];
    inv[0] = m[5]*m[10]*m[15]-m[5]*m[11]*m[14]-m[9]*m[6]*m[15]+m[9]*m[7]*m[14]+m[13]*m[6]*m[11]-m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15]+m[4]*m[11]*m[14]+m[8]*m[6]*m[15]-m[8]*m[7]*m[14]-m[12]*m[6]*m[11]+m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15]-m[4]*m[11]*m[13]-m[8]*m[5]*m[15]+m[8]*m[7]*m[13]+m[12]*m[5]*m[11]-m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14]+m[4]*m[10]*m[13]+m[8]*m[5]*m[14]-m[8]*m[6]*m[13]-m[12]*m[5]*m[10]+m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15]+m[1]*m[11]*m[14]+m[9]*m[2]*m[15]-m[9]*m[3]*m[14]-m[13]*m[2]*m[11]+m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15]-m[0]*m[11]*m[14]-m[8]*m[2]*m[15]+m[8]*m[3]*m[14]+m[12]*m[2]*m[11]-m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15]+m[0]*m[11]*m[13]+m[8]*m[1]*m[15]-m[8]*m[3]*m[13]-m[12]*m[1]*m[11]+m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14]-m[0]*m[10]*m[13]-m[8]*m[1]*m[14]+m[8]*m[2]*m[13]+m[12]*m[1]*m[10]-m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15]-m[1]*m[7]*m[14]-m[5]*m[2]*m[15]+m[5]*m[3]*m[14]+m[13]*m[2]*m[7]-m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15]+m[0]*m[7]*m[14]+m[4]*m[2]*m[15]-m[4]*m[3]*m[14]-m[12]*m[2]*m[7]+m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15]-m[0]*m[7]*m[13]-m[4]*m[1]*m[15]+m[4]*m[3]*m[13]+m[12]*m[1]*m[7]-m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14]+m[0]*m[6]*m[13]+m[4]*m[1]*m[14]-m[4]*m[2]*m[13]-m[12]*m[1]*m[6]+m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11]+m[1]*m[7]*m[10]+m[5]*m[2]*m[11]-m[5]*m[3]*m[10]-m[9]*m[2]*m[7]+m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11]-m[0]*m[7]*m[10]-m[4]*m[2]*m[11]+m[4]*m[3]*m[10]+m[8]*m[2]*m[7]-m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11]+m[0]*m[7]*m[9]+m[4]*m[1]*m[11]-m[4]*m[3]*m[9]-m[8]*m[1]*m[7]+m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10]-m[0]*m[6]*m[9]-m[4]*m[1]*m[10]+m[4]*m[2]*m[9]+m[8]*m[1]*m[6]-m[8]*m[2]*m[5];
    double det = m[0]*inv[0]+m[1]*inv[4]+m[2]*inv[8]+m[3]*inv[12];
    if (det == 0.0 || det != det) return 0;
    det = 1.0 / det;
    for (int i = 0; i < 16; i++) o[i] = inv[i] * det;
    return 1;
}

static void fsr3_norm3(const double* a, float* o)
{
    double l = sqrt(a[0]*a[0] + a[1]*a[1] + a[2]*a[2]); if (l <= 0) l = 1;
    o[0] = (float)(a[0]/l); o[1] = (float)(a[1]/l); o[2] = (float)(a[2]/l);
}

/* The camera's pose, near, far and vertical field of view from clip = M * world (rsx_fsr3.h fsr3_pose). */
static void fsr3_pose(void)
{
    const double* m = s_fsr3.m;
    const double* r0 = m; const double* r1 = m + 4; const double* r2 = m + 8; const double* r3 = m + 12;
    double c[3];
    { const double a[3] = {r0[0], r0[1], r0[2]}, b[3] = {r1[0], r1[1], r1[2]}, d[3] = {r3[0], r3[1], r3[2]};
      double bxd[3] = {b[1]*d[2]-b[2]*d[1], b[2]*d[0]-b[0]*d[2], b[0]*d[1]-b[1]*d[0]};
      double dxa[3] = {d[1]*a[2]-d[2]*a[1], d[2]*a[0]-d[0]*a[2], d[0]*a[1]-d[1]*a[0]};
      double axb[3] = {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
      const double det = a[0]*bxd[0] + a[1]*bxd[1] + a[2]*bxd[2];
      if (det != 0.0)
          for (int i = 0; i < 3; i++) c[i] = -(r0[3]*bxd[i] + r1[3]*dxa[i] + r3[3]*axb[i]) / det;
      else c[0] = c[1] = c[2] = 0; }
    double f[3] = {r3[0], r3[1], r3[2]};
    const double fl = sqrt(f[0]*f[0] + f[1]*f[1] + f[2]*f[2]);
    fsr3_norm3(f, s_fsr3.fwd);
    double ri[3], u[3];
    for (int i = 0; i < 3; i++) { ri[i] = r0[i]; u[i] = r1[i]; }
    { double k = ri[0]*s_fsr3.fwd[0] + ri[1]*s_fsr3.fwd[1] + ri[2]*s_fsr3.fwd[2];
      for (int i = 0; i < 3; i++) ri[i] -= k * s_fsr3.fwd[i];
      k = u[0]*s_fsr3.fwd[0] + u[1]*s_fsr3.fwd[1] + u[2]*s_fsr3.fwd[2];
      for (int i = 0; i < 3; i++) u[i] -= k * s_fsr3.fwd[i]; }
    const double ul = sqrt(u[0]*u[0] + u[1]*u[1] + u[2]*u[2]);
    fsr3_norm3(ri, s_fsr3.right); fsr3_norm3(u, s_fsr3.up);
    for (int i = 0; i < 3; i++) s_fsr3.pos[i] = (float)c[i];
    s_fsr3.fovy = (ul > 0 && fl > 0) ? (float)(2.0 * atan(fl / ul)) : 0.9f;
    if (!(s_fsr3.fovy > 0.05f && s_fsr3.fovy < 3.0f)) s_fsr3.fovy = 0.9f;
    double nf[2];
    for (int k = 0; k < 2; k++) {
        const double v = (double)k, s2 = s_fsr3.s[2], t2 = s_fsr3.t[2];
        const double a = r2[0]*c[0] + r2[1]*c[1] + r2[2]*c[2] + r2[3], b = (r2[0]*f[0] + r2[1]*f[1] + r2[2]*f[2]) / (fl ? fl : 1);
        const double cc = r3[0]*c[0] + r3[1]*c[1] + r3[2]*c[2] + r3[3], d = fl;
        const double den = s2 * b - (v - t2) * d;
        nf[k] = den != 0.0 ? ((v - t2) * cc - s2 * a) / den : 0.0;
    }
    s_fsr3.near_ = nf[0] > 1e-4 ? (float)nf[0] : 0.1f;
    s_fsr3.far_ = nf[1] > s_fsr3.near_ ? (float)nf[1] : s_fsr3.near_ * 10000.0f;
    if (s_fsr3.far_ > 1e7f || s_fsr3.far_ != s_fsr3.far_) s_fsr3.far_ = 1e7f;
}

/* The camera-motion pass (rsx_fsr3.h's, with every size in constants: the console's HLSL compiler fallback, vkd3d's,
 * has no GetDimensions on a RWTexture2D). Its DXBC is in the shader pack (shaders/dxbc, d3dcompiler_47). */
static const char k_fsr3_mv_src[] =
    "cbuffer C : register(b0) { row_major float4x4 inv_cur; row_major float4x4 prev; float4 s; float4 t; };\n"
    "Texture2D<float> D : register(t0);\n"
    "Texture2D<float4> V : register(t1);\n"
    "cbuffer C2 : register(b1) { float4 o; float4 sz; };\n"
    "RWTexture2D<float2> MV : register(u0);\n"
    "RWTexture2D<float> DO : register(u1);\n"
    "[numthreads(8, 8, 1)] void cs(uint3 id : SV_DispatchThreadID) {\n"
    "    const uint w = (uint)sz.x, h = (uint)sz.y, dw = (uint)sz.z, dh = (uint)sz.w;\n"
    "    if (id.x >= w || id.y >= h) return;\n"
    "    const uint kx = max(dw / w, 1u), ky = max(dh / h, 1u);\n"
    "    const uint2 b0 = uint2(id.x * dw / w, id.y * dh / h);\n"
    "    float d = 1.0;\n"
    "    for (uint y = 0; y < ky && y < 4; y++) for (uint x = 0; x < kx && x < 4; x++)\n"
    "        d = min(d, D[min(b0 + uint2(x, y), uint2(dw - 1, dh - 1))]);\n"
    "    DO[id.xy] = d;\n"
    "    const float2 win = (float2(id.xy) + 0.5) / float2(s.w, t.w);\n"
    "    const float3 ndc = float3((win - t.xy) / s.xy, (d - t.z) / s.z);\n"
    "    float4 p = mul(inv_cur, float4(ndc, 1.0));\n"
    "    float4 q = mul(prev, p);\n"
    "    float2 mv = 0.0;\n"
    "    if (abs(q.w) > 1e-6 && abs(p.w) > 1e-12) {\n"
    "        const float2 wp = (q.xy / q.w) * s.xy + t.xy;\n"
    "        mv = (wp - win) * float2(s.w, t.w);\n"
    "    }\n"
    "    if (o.x > 0.0) {\n"
    "        const uint vw = (uint)o.z, vh = (uint)o.w;\n"
    "        const uint vx = max(vw / w, 1u), vy = max(vh / h, 1u);\n"
    "        bool found = false;\n"
    "        for (uint y = 0; y < vy && y < 4 && !found; y++) for (uint x = 0; x < vx && x < 4 && !found; x++) {\n"
    "            const float4 ve = V[min(uint2(id.x * vw / w + x, id.y * vh / h + y), uint2(vw - 1, vh - 1))];\n"
    "            if (ve.x < 10000.0) { mv = -((ve.xy - o.y) / o.y) * s.xy * float2(s.w, t.w); found = true; }\n"
    "        }\n"
    "    }\n"
    "    MV[id.xy] = mv;\n"
    "}\n";

static int fsr3_cs_init(void)
{
    if (s_fsr3.pso) return 1;
    if (s_fsr3.cs_failed || !s_fsr3.dev) return 0;
    s_fsr3.cs_failed = 1;
    ID3DBlob* cs = NULL; ID3DBlob* err = NULL;
    if (FAILED(D3DCompile(k_fsr3_mv_src, sizeof k_fsr3_mv_src - 1, "fsr3_mv_ps5", NULL, NULL, "cs", "cs_5_0",
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &err))) {
        fprintf(stderr, "[fsr3] camera motion shader: %s\n", err ? (const char*)err->lpVtbl->GetBufferPointer(err) : "?");
        if (err) err->lpVtbl->Release(err);
        return 0;
    }
    D3D12_DESCRIPTOR_RANGE rg[2]; memset(rg, 0, sizeof rg);
    rg[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; rg[0].NumDescriptors = 2;
    rg[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; rg[1].NumDescriptors = 2; rg[1].OffsetInDescriptorsFromTableStart = 2;
    D3D12_ROOT_PARAMETER rp[3]; memset(rp, 0, sizeof rp);
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 40;
    rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[1].DescriptorTable.NumDescriptorRanges = 2;
    rp[1].DescriptorTable.pDescriptorRanges = rg; rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    rp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[2].Constants.Num32BitValues = 8;
    rp[2].Constants.ShaderRegister = 1; rp[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rd; memset(&rd, 0, sizeof rd); rd.NumParameters = 3; rd.pParameters = rp;
    ID3DBlob* sig = NULL;
    if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err))) { cs->lpVtbl->Release(cs); return 0; }
    ID3D12Device* dev = s_fsr3.dev;
    HRESULT hr = dev->lpVtbl->CreateRootSignature(dev, 0, sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig),
                                                  &IID_ID3D12RootSignature, (void**)&s_fsr3.rs);
    sig->lpVtbl->Release(sig);
    if (FAILED(hr)) { cs->lpVtbl->Release(cs); return 0; }
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd);
    pd.pRootSignature = s_fsr3.rs;
    pd.CS.pShaderBytecode = cs->lpVtbl->GetBufferPointer(cs); pd.CS.BytecodeLength = cs->lpVtbl->GetBufferSize(cs);
    hr = dev->lpVtbl->CreateComputePipelineState(dev, &pd, &IID_ID3D12PipelineState, (void**)&s_fsr3.pso);
    cs->lpVtbl->Release(cs);
    if (FAILED(hr)) { s_fsr3.pso = NULL; return 0; }
    D3D12_DESCRIPTOR_HEAP_DESC hd; memset(&hd, 0, sizeof hd);
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = 4; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(dev->lpVtbl->CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_fsr3.heap))) { s_fsr3.pso = NULL; return 0; }
    s_fsr3.cs_failed = 0;
    return 1;
}

/* The depth copy at w x h (made again when the size changes), its descriptors and the motion target. */
static int fsr3_raw(unsigned w, unsigned h)
{
    if (s_fsr3.ps5_common != 1) return 0;
    if (s_fsr3.rawdepth && s_fsr3.dw == w && s_fsr3.dh == h) return 1;
    if (!fsr3_cs_init()) return 0;
    if (s_fsr3.rawdepth) {   /* wait for the GPU before dropping the old one */
        if (s_fsr3.fnext) {
            s_fsr3.fence->lpVtbl->SetEventOnCompletion(s_fsr3.fence, s_fsr3.fnext, s_fsr3.ev);
            WaitForSingleObject(s_fsr3.ev, 2000);
        }
        s_fsr3.rawdepth->lpVtbl->Release(s_fsr3.rawdepth); s_fsr3.rawdepth = NULL;
    }
    ID3D12Device* dev = s_fsr3.dev;
    s_fsr3.rawdepth = fsr3_tex(dev, w, h, DXGI_FORMAT_R32_FLOAT, L"fsr3-scene-depth");
    if (!s_fsr3.rawdepth) return 0;
    s_fsr3.dw = w; s_fsr3.dh = h;
    const UINT step = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_CPU_DESCRIPTOR_HANDLE h0; s_fsr3.heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(s_fsr3.heap, &h0);
    D3D12_SHADER_RESOURCE_VIEW_DESC sv; memset(&sv, 0, sizeof sv);
    sv.Format = DXGI_FORMAT_R32_FLOAT; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
    dev->lpVtbl->CreateShaderResourceView(dev, s_fsr3.rawdepth, &sv, h0);
    { D3D12_CPU_DESCRIPTOR_HANDLE h1 = h0; h1.ptr += step;   /* t1: the velocity target, or a null view */
      D3D12_SHADER_RESOURCE_VIEW_DESC vv = sv; vv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
      dev->lpVtbl->CreateShaderResourceView(dev, s_fsr3.vel, &vv, h1); }
    D3D12_UNORDERED_ACCESS_VIEW_DESC uv; memset(&uv, 0, sizeof uv);
    uv.Format = DXGI_FORMAT_R16G16_FLOAT; uv.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    h0.ptr += 2 * step;
    dev->lpVtbl->CreateUnorderedAccessView(dev, s_fsr3.mv, NULL, &uv, h0);
    uv.Format = DXGI_FORMAT_R32_FLOAT; h0.ptr += step;
    dev->lpVtbl->CreateUnorderedAccessView(dev, s_fsr3.depth, NULL, &uv, h0);
    fprintf(stderr, "[fsr3] scene depth %ux%u -> depth and camera motion at %ux%u\n", w, h, s_fsr3.w, s_fsr3.h);
    return 1;
}

/* The velocity target (rsx_fsr3.h af-3, copied). */
static int fsr3_vel_target(unsigned w, unsigned h)
{
    if (s_fsr3.vel && s_fsr3.vel_w == w && s_fsr3.vel_h == h) return 1;
    if (!s_fsr3.heap || !s_fsr3.rawdepth) return 0;
    ID3D12Device* dev = s_fsr3.dev;
    if (s_fsr3.vel) return 0;   /* size changed mid-run: no objects */
    if (!s_fsr3.vel_rtv) {
        D3D12_DESCRIPTOR_HEAP_DESC hd; memset(&hd, 0, sizeof hd);
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 1;
        if (FAILED(dev->lpVtbl->CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_fsr3.vel_rtv))) return 0;
    }
    D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd; memset(&rd, 0, sizeof rd);
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width = w; rd.Height = h; rd.DepthOrArraySize = 1;
    rd.MipLevels = 1; rd.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE cv; memset(&cv, 0, sizeof cv); cv.Format = rd.Format;
    cv.Color[0] = cv.Color[1] = cv.Color[2] = cv.Color[3] = FSR3_VEL_NONE;
    if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                    &cv, &IID_ID3D12Resource, (void**)&s_fsr3.vel))) { s_fsr3.vel = NULL; return 0; }
    s_fsr3.vel->lpVtbl->SetName(s_fsr3.vel, L"fsr3-velocity");
    s_fsr3.vel_w = w; s_fsr3.vel_h = h;
    D3D12_CPU_DESCRIPTOR_HANDLE r0; s_fsr3.vel_rtv->lpVtbl->GetCPUDescriptorHandleForHeapStart(s_fsr3.vel_rtv, &r0);
    dev->lpVtbl->CreateRenderTargetView(dev, s_fsr3.vel, NULL, r0);
    const UINT step = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_CPU_DESCRIPTOR_HANDLE h1; s_fsr3.heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(s_fsr3.heap, &h1); h1.ptr += step;
    D3D12_SHADER_RESOURCE_VIEW_DESC vv; memset(&vv, 0, sizeof vv);
    vv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; vv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    vv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; vv.Texture2D.MipLevels = 1;
    dev->lpVtbl->CreateShaderResourceView(dev, s_fsr3.vel, &vv, h1);
    fprintf(stderr, "[fsr3] moving objects: velocity target %ux%u\n", w, h);
    return 1;
}

/* The camera-motion pass into list l (rsx_fsr3.h fsr3_cam_motion; the sizes as constants). */
static void fsr3_cam_motion(ID3D12GraphicsCommandList* l)
{
    float k[40];
    double inv[16];
    if (!fsr3_inv4(s_fsr3.m, inv)) { for (int i = 0; i < 16; i++) inv[i] = (i % 5) ? 0.0 : 1.0; }
    const double* pv = s_fsr3.have_prev ? s_fsr3.mprev : s_fsr3.m;
    for (int i = 0; i < 16; i++) { k[i] = (float)inv[i]; k[16 + i] = (float)pv[i]; }
    const float ox = s_fsr3.hx * (float)s_fsr3.w / (float)s_fsr3.dw, oy = s_fsr3.hy * (float)s_fsr3.h / (float)s_fsr3.dh;
    k[32] = s_fsr3.s[0]; k[33] = s_fsr3.s[1]; k[34] = s_fsr3.s[2] != 0 ? s_fsr3.s[2] : 1.0f; k[35] = ox;
    k[36] = s_fsr3.t[0]; k[37] = s_fsr3.t[1]; k[38] = s_fsr3.t[2]; k[39] = oy;
    D3D12_RESOURCE_BARRIER b[2]; memset(b, 0, sizeof b);
    for (int i = 0; i < 2; i++) {
        b[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b[i].Transition.pResource = i ? s_fsr3.depth : s_fsr3.mv;
        b[i].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b[i].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        b[i].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    }
    l->lpVtbl->ResourceBarrier(l, 2, b);
    l->lpVtbl->SetDescriptorHeaps(l, 1, &s_fsr3.heap);
    l->lpVtbl->SetComputeRootSignature(l, s_fsr3.rs);
    l->lpVtbl->SetPipelineState(l, s_fsr3.pso);
    l->lpVtbl->SetComputeRoot32BitConstants(l, 0, 40, k, 0);
    const int use_vel = s_fsr3.obj_on && s_fsr3.vel && s_fsr3.vel_have;
    { const float o2[8] = { use_vel ? 1.0f : 0.0f, s_fsr3.c466y != 0.0f ? s_fsr3.c466y : 0.5f,
                            (float)s_fsr3.vel_w, (float)s_fsr3.vel_h,
                            (float)s_fsr3.w, (float)s_fsr3.h, (float)s_fsr3.dw, (float)s_fsr3.dh };
      l->lpVtbl->SetComputeRoot32BitConstants(l, 2, 8, o2, 0); }
    D3D12_RESOURCE_BARRIER vb; memset(&vb, 0, sizeof vb);
    vb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; vb.Transition.pResource = s_fsr3.vel;
    vb.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    vb.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    vb.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    if (s_fsr3.vel) l->lpVtbl->ResourceBarrier(l, 1, &vb);
    D3D12_GPU_DESCRIPTOR_HANDLE g0; s_fsr3.heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(s_fsr3.heap, &g0);
    l->lpVtbl->SetComputeRootDescriptorTable(l, 1, g0);
    l->lpVtbl->Dispatch(l, (s_fsr3.w + 7) / 8, (s_fsr3.h + 7) / 8, 1);
    vb.Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    vb.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    if (s_fsr3.vel) l->lpVtbl->ResourceBarrier(l, 1, &vb);
    for (int i = 0; i < 2; i++) {
        b[i].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        b[i].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    }
    l->lpVtbl->ResourceBarrier(l, 2, b);
}

/* Once per frame: the pose and whether the camera cut (rsx_fsr3.h fsr3_frame_camera). */
static int fsr3_frame_camera(void)
{
    if (s_fsr3.cam_stamp == s_fsr3.frame_id + 1u) return s_fsr3.cam_reset;
    s_fsr3.cam_stamp = s_fsr3.frame_id + 1u;
    fsr3_pose();
    if (s_fsr3.have_prev) {
        double dn = 0, nn = 0;
        for (int i = 0; i < 16; i++) { const double d = s_fsr3.m[i] - s_fsr3.mprev[i]; dn += d * d; nn += s_fsr3.m[i] * s_fsr3.m[i]; }
        if (dn > 0.0625 * nn) { s_fsr3.have_prev = 0; s_fsr3.resets++; }
    }
    s_fsr3.cam_reset = !s_fsr3.have_prev;
    return s_fsr3.cam_reset;
}

/* ---- PS5 frame generation: setup ---------------------------------------------------------------------------------- */
/* v00.92: what frame generation and anti-aliasing both use, made once for a w x h swap chain (the walker's thread,
 * between frames): the swap chain's depth and motion images, the camera-motion list and fence, the scene camera's and
 * the moving objects' switches. 1: made. */
static int fsr3_ps5_common(ID3D12Device* dev, ID3D12CommandQueue* q, unsigned w, unsigned h)
{
    if (s_fsr3.ps5_common) return s_fsr3.ps5_common == 1;
    s_fsr3.ps5_common = -1;   /* until made */
    s_fsr3.dev = dev; s_fsr3.q = q; s_fsr3.w = w; s_fsr3.h = h;
    ps5up_read();
    int ok = 1;
    for (int i = 0; i < FSR3_LISTS && ok; i++)
        ok = SUCCEEDED(dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT,
                       &IID_ID3D12CommandAllocator, (void**)&s_fsr3.alloc[i]));
    ok = ok && SUCCEEDED(dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, s_fsr3.alloc[0], NULL,
                         &IID_ID3D12GraphicsCommandList, (void**)&s_fsr3.list));
    if (ok) s_fsr3.list->lpVtbl->Close(s_fsr3.list);
    ok = ok && SUCCEEDED(dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void**)&s_fsr3.fence));
    if (ok) s_fsr3.ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    ok = ok && s_fsr3.ev && SUCCEEDED(ps5_d3d12_fg_texture(dev, w, h, DXGI_FORMAT_R32_FLOAT, &s_fsr3.depth)) &&
         SUCCEEDED(ps5_d3d12_fg_texture(dev, w, h, DXGI_FORMAT_R16G16_FLOAT, &s_fsr3.mv));
    if (!ok) return 0;
    { const char* e = getenv("FSR3_FG_CAMERA"); s_fsr3.cam_on = !(e && e[0] == '0'); }
    s_fsr3.obj_on = s_fsr3.cam_on && fsr3_env_on("FSR3_OBJECTS");
    if (s_fsr3.obj_on && fsr3_patch("Disable Motion Blur", "Disable Motion Blur")) {
        fprintf(stderr, "[fsr3] moving objects off: the 'Disable Motion Blur' patch is on (the title's velocity draws are needed)\n");
        s_fsr3.obj_on = 0;
    }
    s_fsr3.ps5_common = 1;
    return 1;
}

/* The PS5's own resources for a w x h swap chain (the walker's thread, between frames): the swap chain's depth and
 * motion images, the camera-motion list, and the swap chain asked to make AMD's contexts. 1: made. */
static int ps5_fg_setup(ID3D12Device* dev, ID3D12CommandQueue* q, unsigned w, unsigned h, const char** why)
{
    *why = "";
    if (s_fsr3.ps5_setup == 1) return 1;
    if (s_fsr3.ps5_setup < 0) { *why = "Frame generation could not start in this session (see the log)."; return 0; }
    unsigned mhz = 0, images = 0;
    const int st = ps5_d3d12_fg_status(&mhz, &images);
    if (st == 0) {
        *why = "Frame generation needs the 120 Hz display mode (a title built with GOWA_PS5_HFR=1, a TV taking 120 Hz).";
        fprintf(stderr, "[fsr3] frame generation off: the display runs at %.2f Hz with %u images (120 Hz needed; "
                        "PS5_FSR3_FG=1 at start forces it on a 60 Hz display, a test)\n", mhz / 1000.0, images);
        return 0;
    }
    s_fsr3.ps5_setup = -1;   /* until made */
    if (!fsr3_ps5_common(dev, q, w, h)) {
        fprintf(stderr, "[fsr3] frame generation off: its resources were not made\n");
        *why = "Frame generation could not start in this session (see the log).";
        return 0;
    }
    if (ps5_d3d12_fg_prepare(w, h) <= 0) {
        fprintf(stderr, "[fsr3] frame generation off: the swap chain cannot make its contexts\n");
        *why = "Frame generation could not start in this session (see the log).";
        return 0;
    }
    s_fsr3.ui_fail = 1;   /* no UI layer: the in-game panel holds generation while it is open (menu_hold) */
    s_fsr3.ps5_setup = 1;
    fprintf(stderr, "[fsr3] frame generation set up: %ux%u, display %.2f Hz with %u images, scene camera %s, moving objects %s, "
                    "debug %u, floor %.0f frames/s (AMD's contexts are made on the swap chain's pacing thread)\n",
            w, h, mhz / 1000.0, images, s_fsr3.cam_on ? "on" : "OFF (no generation)",
            s_fsr3.obj_on ? "from the velocity draws" : "camera motion only (optical flow for the rest)",
            s_fsr3.debug_flags, s_fsr3.floor_fps);
    fflush(stderr);
    return 1;
}

/* ---- v00.92: FSR 3 anti-aliasing: setup ------------------------------------------------------------------------- */
/* AMD's Halton sequence (ffx_fsr3upscaler.cpp halton / ffxFsr3UpscalerGetJitterOffset): offsets in pixels. */
static float fsr3_halton(int index, int base)
{
    float f = 1.0f, r = 0.0f;
    for (int i = index; i > 0; i /= base) { f /= (float)base; r += f * (float)(i % base); }
    return r;
}
static void fsr3_jitter_set(void)
{
    if (s_fsr3.phases <= 0 || !s_fsr3.aa_jitter) { s_fsr3.jx = s_fsr3.jy = 0; return; }
    const int i = s_fsr3.jit_index % s_fsr3.phases;
    s_fsr3.jx = fsr3_halton(i + 1, 2) - 0.5f;
    s_fsr3.jy = fsr3_halton(i + 1, 3) - 0.5f;
}
/* The anti-aliasing for a w x h render into w x h back buffers: our colour copy and output, AMD's contexts (made
 * here, on the walker's thread), the jitter. 1: on. */
static int fsr3_aa_setup(ID3D12Device* dev, ID3D12CommandQueue* q, unsigned rw, unsigned rh, unsigned bw, unsigned bh,
                         const char** why)
{
    *why = "";
    if (s_fsr3.aa_state == 1 && s_fsr3.scale_on) return 1;
    if (s_fsr3.aa_state < 0) { *why = "FSR anti-aliasing could not start in this session (see the log)."; return 0; }
    if (rw != bw || rh != bh) {
        fprintf(stderr, "[fsr3] anti-aliasing off: the render (%ux%u) is not the back buffers' size (%ux%u)\n", rw, rh, bw, bh);
        *why = "Needs the full internal resolution, or the Upscaler Off and a restart.";
        return 0;
    }
    if (s_fsr3.aa_state == 1) {   /* v00.93: the menu's switch back on: AMD's contexts and our images were kept */
        s_fsr3.jit_index = 0; fsr3_jitter_set();
        s_fsr3.jit_advance = 0; s_fsr3.up_prev_ok = 0; s_fsr3.up_last_us = 0;
        s_fsr3.scale_want = 1; s_fsr3.native = 1; s_fsr3.scale_on = 1;
        fprintf(stderr, "[fsr3] anti-aliasing back ON (AMD's contexts kept from before)\n");
        return 1;
    }
    s_fsr3.aa_state = -1;   /* until made */
    const unsigned long long t0 = fsr3_now_us();
    int ok = fsr3_ps5_common(dev, q, bw, bh) && s_fsr3.cam_on;
    if (ok && !s_fsr3.aa_in) ok = SUCCEEDED(ps5_d3d12_fg_texture(dev, bw, bh, DXGI_FORMAT_R8G8B8A8_UNORM, &s_fsr3.aa_in));
    if (ok && !s_fsr3.upout) ok = SUCCEEDED(ps5_d3d12_fg_texture(dev, bw, bh, DXGI_FORMAT_R8G8B8A8_UNORM, &s_fsr3.upout));
    if (ok) ok = ps5_d3d12_aa_prepare(bw, bh) == 1;
    if (!ok) {
        fprintf(stderr, "[fsr3] anti-aliasing off: %s\n", !s_fsr3.cam_on ? "it needs the scene camera (FSR3_FG_CAMERA=0)"
                                                     : "its resources or AMD's contexts were not made (see the log)");
        *why = "FSR anti-aliasing could not start in this session (see the log).";
        return 0;
    }
    { const char* e = getenv("PS5_FSR3_AA_JITTER"); s_fsr3.aa_jitter = !(e && e[0] == '0'); }
    { const char* e = getenv("PS5_FSR3_AA_SHARP"); s_fsr3.aa_sharp = e ? (float)atof(e) : 0.0f; }
    s_fsr3.aa_flags = fsr3_env_on("PS5_FSR3_AA_DEBUG") ? 1u : 0u;
    s_fsr3.phases = 8;   /* ffxFsr3UpscalerGetJitterPhaseCount at 1x: 8 x (display / render)^2 */
    s_fsr3.jit_index = 0; fsr3_jitter_set();
    s_fsr3.jit_advance = 0; s_fsr3.up_prev_ok = 0; s_fsr3.up_last_us = 0;
    s_fsr3.scale_want = 1; s_fsr3.native = 1; s_fsr3.scale_on = 1;
    s_fsr3.aa_state = 1;
    fprintf(stderr, "[fsr3] anti-aliasing ON: FSR 3 upscaler at %ux%u in and out, %d jitter phases%s, moving objects %s, "
                    "sharpness %.2f%s (%.0f ms)\n", bw, bh, s_fsr3.phases, s_fsr3.aa_jitter ? "" : " (JITTER OFF, a test)",
            s_fsr3.obj_on ? "from the velocity draws" : "camera motion only", s_fsr3.aa_sharp,
            s_fsr3.aa_flags ? ", FSR's DEBUG VIEW" : "", (double)(fsr3_now_us() - t0) / 1000.0);
    fflush(stderr);
    return 1;
}

/* After the swap chain is made (rsx_live_draw.c's fsr3_scale_init call): frame generation from the start. */
static void fsr3_scale_init(ID3D12Device* dev, ID3D12CommandQueue* q, unsigned rw, unsigned rh, unsigned bw, unsigned bh)
{
    s_fsr3.w = bw; s_fsr3.h = bh;   /* the back buffers' size, for the menu */
    const char* why = "";
    if (fsr3_fg_load()) {
        if (ps5_fg_setup(dev, q, bw, bh, &why)) {
            s_fsr3.on = 1; s_fsr3.user_off = 0; s_fsr3.was_enabled = 0;
        } else {
            snprintf(s_ps5up.why, sizeof s_ps5up.why, "%s", why);
        }
    }
    { const char* f = getenv("LD_FSR");   /* v00.93: the quick menu's saved choice (fsr=aa) */
      if (fsr3_env_on("PS5_FSR3_AA") || (f && !strcmp(f, "aa"))) {   /* v00.92 */
          if (s_fsr3.on) fprintf(stderr, "[fsr3] anti-aliasing not started: frame generation is on (one or the other)\n");
          else fsr3_aa_setup(dev, q, rw, rh, bw, bh, &why);
      } }
}

static int fsr3_fg_make_swapchain(void* factory, ID3D12Device* dev, ID3D12CommandQueue* q, HWND hwnd,
                                  DXGI_SWAP_CHAIN_DESC1* scd, IDXGISwapChain1** out)
{
    (void)factory; (void)dev; (void)q; (void)hwnd; (void)scd; (void)out;
    fsr3_fg_load();
    return 0;   /* the PS5's own swap chain does frame generation itself */
}

/* ---- the frame -------------------------------------------------------------------------------------------------- */
static void fsr3_frame_end(void);
/* Whether this frame gets a generated frame (rsx_fsr3.h fsr3_fg_decide: the floor, the menu's hold; the floor only
 * pauses on the PS5). */
static int fsr3_fg_decide(int game)
{
    if (s_fsr3.dec_stamp == s_fsr3.frame_id + 1 && s_fsr3.dec_game == game) return s_fsr3.dec_enable;
    const int first = s_fsr3.dec_stamp != s_fsr3.frame_id + 1;
    const unsigned long long now = fsr3_now_us();
    const int scene = s_fsr3.cam_on ? (s_fsr3.have && s_fsr3.rawdepth && s_fsr3.pso) : 0;
    if (first) {
        if (game && s_fsr3.floor_fps > 0.0f) {
            if (!s_fsr3.fl_us) s_fsr3.fl_us = now;
            s_fsr3.fl_n++;
            if (now - s_fsr3.fl_us >= 1500000ull) {
                const float r = (float)s_fsr3.fl_n * 1e6f / (float)(now - s_fsr3.fl_us);
                if (!s_fsr3.below) {
                    s_fsr3.fl_low = r < s_fsr3.floor_fps ? s_fsr3.fl_low + 1 : 0;
                    if (s_fsr3.fl_low >= 2) {
                        s_fsr3.below = 1; s_fsr3.fl_trips++;
                        fprintf(stderr, "[fsr3] below the floor (%.1f frames/s < %.0f): generation paused\n", r, s_fsr3.floor_fps);
                    }
                } else if (r >= s_fsr3.floor_fps + 2.0f) {
                    s_fsr3.below = 0; s_fsr3.fl_low = 0;
                    fprintf(stderr, "[fsr3] above the floor again (%.1f frames/s): generation back\n", r);
                }
                s_fsr3.fl_us = now; s_fsr3.fl_n = 0;
            }
        }
        if (s_fsr3.below) s_fsr3.win_floor++;
        s_fsr3.dec_hold = s_fsr3.menu_hold > 0;
        if (s_fsr3.menu_hold > 0) s_fsr3.menu_hold--;
    }
    s_fsr3.dec_enable = game && scene && !s_fsr3.below && !s_fsr3.user_off && !s_fsr3.dec_hold;
    s_fsr3.dec_stamp = s_fsr3.frame_id + 1; s_fsr3.dec_game = game;
    return s_fsr3.dec_enable;
}
static __attribute__((unused)) int fsr3_fg_ui(ID3D12Resource* res) { (void)res; return res == NULL; }   /* no UI layer on the PS5 */

/* Right before Present (ld_present): this frame's camera motion, and the swap chain told what to do with it. */
static void fsr3_fg_before_present(int game)
{
    if (!s_fsr3.on || s_fsr3.ps5_setup != 1) {
        if (s_fsr3.scale_on) { s_fsr3.frame_id++; fsr3_frame_end(); }   /* v00.92: anti-aliasing alone */
        return;
    }
    const unsigned long long now = fsr3_now_us();
    const float dt = s_fsr3.last_us ? (float)(now - s_fsr3.last_us) / 1000.0f : 16.7f;
    s_fsr3.last_us = now;
    int enable = fsr3_fg_decide(game);
    if (enable && ps5_d3d12_fg_status(NULL, NULL) != 2) { enable = 0; s_fsr3.win_notready++; }
    int reset = !s_fsr3.was_enabled;
    if (enable && s_fsr3.cam_on) {
        if (fsr3_frame_camera()) reset = 1;
        s_fsr3.win_scene++;
    }
    s_fsr3.frame_id++;
    ps5_d3d12_fg_inputs_t in; memset(&in, 0, sizeof in);
    in.size = sizeof in;
    if (enable) {
        const unsigned i = s_fsr3.ai; s_fsr3.ai = (s_fsr3.ai + 1) % FSR3_LISTS;
        if (s_fsr3.fv[i] && s_fsr3.fence->lpVtbl->GetCompletedValue(s_fsr3.fence) < s_fsr3.fv[i]) {
            s_fsr3.fence->lpVtbl->SetEventOnCompletion(s_fsr3.fence, s_fsr3.fv[i], s_fsr3.ev);
            WaitForSingleObject(s_fsr3.ev, 2000);
        }
        s_fsr3.alloc[i]->lpVtbl->Reset(s_fsr3.alloc[i]);
        s_fsr3.list->lpVtbl->Reset(s_fsr3.list, s_fsr3.alloc[i], NULL);
        fsr3_cam_motion(s_fsr3.list);
        s_fsr3.list->lpVtbl->Close(s_fsr3.list);
        ID3D12CommandList* l = (ID3D12CommandList*)s_fsr3.list;
        s_fsr3.q->lpVtbl->ExecuteCommandLists(s_fsr3.q, 1, &l);   /* behind the frame's lists, before the Present */
        s_fsr3.fv[i] = ++s_fsr3.fnext;
        s_fsr3.q->lpVtbl->Signal(s_fsr3.q, s_fsr3.fence, s_fsr3.fv[i]);
        in.enable = 1; in.reset = reset; in.dt_ms = dt;
        in.cam_near = s_fsr3.near_; in.cam_far = s_fsr3.far_; in.fovy = s_fsr3.fovy;
        for (int k = 0; k < 3; k++) { in.cam_pos[k] = s_fsr3.pos[k]; in.cam_up[k] = s_fsr3.up[k];
                                      in.cam_right[k] = s_fsr3.right[k]; in.cam_fwd[k] = s_fsr3.fwd[k]; }
        in.depth = s_fsr3.depth; in.motion = s_fsr3.mv;
        in.flags = s_fsr3.debug_flags;
        in.multi = s_ps5up.fg_multi;
        s_fsr3.win_gen++; s_fsr3.tot_gen++;
    } else { s_fsr3.win_off++; s_fsr3.tot_off++; }
    ps5_d3d12_fg_next(&in);
    s_fsr3.was_enabled = enable;
    fsr3_frame_end();
    s_fsr3.win_game++;
    if (!s_fsr3.win_us) s_fsr3.win_us = now;
    else if (now - s_fsr3.win_us >= 10000000ull) {
        const double sec = (double)(now - s_fsr3.win_us) / 1e6;
        fprintf(stderr, "[fsr3] %.1f game frames/s (%u with generation, %u without; %u waited for the swap chain's contexts; "
                        "%u scene cameras, %u cuts) -> ~%.1f shown/s; near %.3g far %.3g fovy %.1f deg; objects %s: %u velocity "
                        "draws, %u skipped; %u below the floor\n",
                (double)s_fsr3.win_game / sec, s_fsr3.win_gen, s_fsr3.win_off, s_fsr3.win_notready, s_fsr3.win_scene,
                s_fsr3.resets, (double)(s_fsr3.win_game + s_fsr3.win_gen) / sec, s_fsr3.near_, s_fsr3.far_,
                s_fsr3.fovy * 57.2958f, s_fsr3.obj_on ? "on" : "off", s_fsr3.win_vel_draws, s_fsr3.win_vel_skip,
                s_fsr3.win_floor);
        s_fsr3.win_floor = s_fsr3.win_notready = 0;
        s_fsr3.win_vel_draws = s_fsr3.win_vel_skip = s_fsr3.win_vel_noreuse = 0;
        s_fsr3.win_game = s_fsr3.win_gen = s_fsr3.win_off = s_fsr3.win_scene = s_fsr3.resets = 0; s_fsr3.win_us = now;
    }
}
/* The frame's end (rsx_fsr3.h fsr3_frame_end). */
static void fsr3_frame_end(void)
{
    if (s_fsr3.cam_on) {
        if (s_fsr3.have) { memcpy(s_fsr3.mprev, s_fsr3.m, sizeof s_fsr3.m); s_fsr3.have_prev = 1; }
        else s_fsr3.have_prev = 0;
        s_fsr3.have = 0;
    }
    s_fsr3.vel_have = 0;
}
/* A frame held back (LD_PSO_LOAD_HOLD) is never presented (rsx_fsr3.h fsr3_frame_held). */
static void fsr3_frame_held(void)
{
    if (!(s_fsr3.on || s_fsr3.scale_on)) return;
    s_fsr3.frame_id++;
    s_fsr3.have = 0;
    s_fsr3.was_enabled = 0;
    fsr3_frame_end();
}

/* FSR 3's upscaler is not on the PS5 */
/* ---- v00.92: FSR 3 anti-aliasing: the frame ------------------------------------------------------------------- */
/* Draw-time jitter for a scene draw (reads the camera, on a scene-sized target; rsx_fsr3.h's). prepass: it writes depth
 * with no colour (the next scene's depth pre-pass): the jitter advances there once after each captured scene, so the
 * pre-pass and its EQUAL colour pass share one offset. The offset in render pixels. */
static void fsr3_jitter_for_draw(int prepass, float* ox, float* oy)
{
    if (prepass && s_fsr3.jit_advance) {
        s_fsr3.jit_advance = 0;
        s_fsr3.jit_index = (s_fsr3.jit_index + 1) % (s_fsr3.phases > 0 ? s_fsr3.phases : 1);
        fsr3_jitter_set();
    }
    *ox = s_fsr3.jx; *oy = s_fsr3.jy;
}

/* In the frame's list l, before the present pass: the presented scene (src, in RENDER_TARGET, sw x sh) anti-aliased into
 * upout (left in PIXEL_SHADER_RESOURCE; fsr3_upscale_done puts it back). 0: not this frame (SMAA's path then). */
static int fsr3_upscale(ID3D12GraphicsCommandList* l, ID3D12Resource* src, unsigned sw, unsigned sh)
{
    if (!s_fsr3.scale_on || !s_fsr3.have || !s_fsr3.rawdepth || !s_fsr3.pso || !s_fsr3.aa_in || !s_fsr3.upout ||
        sw != s_fsr3.w || sh != s_fsr3.h) {
        s_fsr3.win_up_skip++; s_fsr3.up_prev_ok = 0; return 0;
    }
    D3D12_RESOURCE_DESC d; src->lpVtbl->GetDesc(src, &d);
    if ((d.Format != DXGI_FORMAT_R8G8B8A8_UNORM && d.Format != DXGI_FORMAT_R8G8B8A8_TYPELESS) || d.Width < sw || d.Height < sh) {
        static unsigned logs;
        if (logs++ < 2) fprintf(stderr, "[fsr3] anti-aliasing: the scene is %ux%u format %d (R8G8B8A8 %ux%u wanted): SMAA's path\n",
                                (unsigned)d.Width, d.Height, (int)d.Format, sw, sh);
        s_fsr3.win_up_skip++; s_fsr3.up_prev_ok = 0; return 0;
    }
    const int reset = fsr3_frame_camera() || !s_fsr3.up_prev_ok;
    fsr3_cam_motion(l);   /* depth and camera (+ objects') motion at w x h, in NON_PIXEL_SHADER_RESOURCE after */
    s_fsr3.mv_stamp = s_fsr3.frame_id + 1u;
    D3D12_RESOURCE_BARRIER b[3]; memset(b, 0, sizeof b);
    for (int i = 0; i < 3; i++) {
        b[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b[i].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    }
    b[0].Transition.pResource = src;
    b[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET; b[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    b[1].Transition.pResource = s_fsr3.aa_in;
    b[1].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE; b[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    l->lpVtbl->ResourceBarrier(l, 2, b);
    D3D12_TEXTURE_COPY_LOCATION sl, dl; memset(&sl, 0, sizeof sl); memset(&dl, 0, sizeof dl);
    sl.pResource = src; sl.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dl.pResource = s_fsr3.aa_in; dl.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_BOX box = { 0, 0, 0, sw, sh, 1 };
    l->lpVtbl->CopyTextureRegion(l, &dl, 0, 0, 0, &sl, &box);
    b[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE; b[0].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    b[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; b[1].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    b[2].Transition.pResource = s_fsr3.upout;
    b[2].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE; b[2].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    l->lpVtbl->ResourceBarrier(l, 3, b);
    const unsigned long long now = fsr3_now_us();
    ps5_d3d12_aa_inputs_t in; memset(&in, 0, sizeof in);
    in.size = sizeof in;
    in.color = s_fsr3.aa_in; in.depth = s_fsr3.depth; in.motion = s_fsr3.mv; in.output = s_fsr3.upout;
    in.width = sw; in.height = sh;
    in.jitter_x = s_fsr3.cap_jx; in.jitter_y = s_fsr3.cap_jy;
    in.dt_ms = s_fsr3.up_last_us ? (float)(now - s_fsr3.up_last_us) / 1000.0f : 16.7f;
    s_fsr3.up_last_us = now;
    in.cam_near = s_fsr3.near_; in.cam_far = s_fsr3.far_; in.fovy = s_fsr3.fovy;
    in.sharpness = s_fsr3.aa_sharp;
    in.reset = reset;
    in.flags = s_fsr3.aa_flags;
    in.result = NULL;
    /* vkd3d hands ps5_d3d12.c this list's command buffer at the marker: with LD_SPLIT a ring record (rsx_ld_split.h
     * LRS_OP_MARKER, the inputs copied), on the recording thread; the output is always written (FSR's, or the scene) */
    l->lpVtbl->SetMarker(l, PS5_D3D12_AA_MARKER, &in, sizeof in);
    const unsigned long long after = fsr3_now_us();
    s_fsr3.aa_marker_us += after - now;
    b[0] = b[2];
    b[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    b[0].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    l->lpVtbl->ResourceBarrier(l, 1, b);
    if (!s_fsr3.aa_win_us) s_fsr3.aa_win_us = now;
    { const unsigned long long f = ps5_d3d12_aa_failures();   /* recorded a frame or two ago, on the recorder */
      if (f != s_fsr3.aa_failed_seen) {
          if (s_fsr3.aa_fails++ < 8) fprintf(stderr, "[fsr3] anti-aliasing: FSR not recorded (%llu frames so far): the plain scene shown\n", f);
          s_fsr3.aa_win_fail += (unsigned)(f - s_fsr3.aa_failed_seen); s_fsr3.aa_failed_seen = f;
          s_fsr3.up_prev_ok = 0;   /* FSR's history starts again */
      } else s_fsr3.up_prev_ok = 1; }
    s_fsr3.win_up++; s_fsr3.tot_up++; s_fsr3.aa_win_frames++;
    if (now - s_fsr3.aa_win_us >= 10000000ull) {
        const double sec = (double)(now - s_fsr3.aa_win_us) / 1e6;
        fprintf(stderr, "[fsr3] anti-aliasing: %.1f frames/s through FSR (%.3f ms a frame in SetMarker), %u not, %u failed, %u "
                        "camera cuts; objects %s: %u velocity draws\n", (double)s_fsr3.aa_win_frames / sec,
                s_fsr3.aa_win_frames ? (double)s_fsr3.aa_marker_us / 1000.0 / s_fsr3.aa_win_frames : 0.0, s_fsr3.win_up_skip,
                s_fsr3.aa_win_fail, s_fsr3.resets, s_fsr3.obj_on ? "on" : "off", s_fsr3.win_vel_draws);
        s_fsr3.aa_win_us = now; s_fsr3.aa_win_frames = s_fsr3.aa_win_fail = 0; s_fsr3.win_up_skip = 0; s_fsr3.aa_marker_us = 0;
        if (!s_fsr3.on) { s_fsr3.resets = 0; s_fsr3.win_vel_draws = 0; s_fsr3.win_vel_skip = 0; }   /* (frame generation's window resets them) */
    }
    return 1;
}
/* v00.93: the menu's switch off (rsx_ingame_menu.h ld_menu_aa_off, the GPU idle): SMAA again at the next frame;
 * AMD's contexts and our images stay made (483 MiB at 3840x2160) for the next switch-on. */
static void fsr3_scale_shutdown(void)
{
    if (!s_fsr3.scale_on) return;
    s_fsr3.scale_on = 0; s_fsr3.scale_want = 0; s_fsr3.native = 0;
    s_fsr3.jx = s_fsr3.jy = 0; s_fsr3.jit_advance = 0; s_fsr3.up_prev_ok = 0;
    fprintf(stderr, "[fsr3] anti-aliasing OFF: SMAA again (AMD's contexts kept for the next switch-on)\n");
}
static void fsr3_upscale_done(ID3D12GraphicsCommandList* l)   /* upout back to NON_PIXEL_SHADER_RESOURCE */
{
    D3D12_RESOURCE_BARRIER b; memset(&b, 0, sizeof b);
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.pResource = s_fsr3.upout;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    l->lpVtbl->ResourceBarrier(l, 1, &b);
}

/* PS5_PP_MS=1 (FSR3_PP_MS=1): the present section's GPU time (rsx_fsr3.h's FSR3_PP_MS, copied): EASU + RCAS + the
 * overlay, from timestamps; a ring of 8 frames, read 6 frames later; the mean every 10 s. */
static struct { int st; ID3D12QueryHeap* qh; ID3D12Resource* rb; double freq; unsigned long long n;
                double sum, mx; unsigned cnt; unsigned long long win_us; int open; } s_ppms;
static void fsr3_ppms_begin(ID3D12Device* dev, ID3D12CommandQueue* q, ID3D12GraphicsCommandList* l)
{
    if (s_ppms.st == 0) {
        s_ppms.st = -1;
        if (!fsr3_env_on("PS5_PP_MS") && !fsr3_env_on("FSR3_PP_MS")) return;
        D3D12_QUERY_HEAP_DESC qd; memset(&qd, 0, sizeof qd); qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP; qd.Count = 16;
        if (FAILED(dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void**)&s_ppms.qh))) return;
        D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rd; memset(&rd, 0, sizeof rd);
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = 16 * 8; rd.Height = 1; rd.DepthOrArraySize = 1;
        rd.MipLevels = 1; rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST,
                                                        NULL, &IID_ID3D12Resource, (void**)&s_ppms.rb))) return;
        UINT64 f = 0; q->lpVtbl->GetTimestampFrequency(q, &f); if (!f) return;
        s_ppms.freq = (double)f; s_ppms.st = 1;
        fprintf(stderr, "[pp-ms] PS5_PP_MS: timing the present section on the GPU\n");
    }
    if (s_ppms.st != 1) return;
    const unsigned slot = (unsigned)(s_ppms.n & 7u);
    if (s_ppms.n >= 6) {
        const unsigned rs = (unsigned)((s_ppms.n - 6) & 7u);
        D3D12_RANGE r = { rs * 16, rs * 16 + 16 }; UINT64* p = NULL;
        if (SUCCEEDED(s_ppms.rb->lpVtbl->Map(s_ppms.rb, 0, &r, (void**)&p)) && p) {
            const UINT64 a = p[rs * 2], b = p[rs * 2 + 1];
            if (b > a && b - a < (UINT64)s_ppms.freq) {
                const double ms = (double)(b - a) * 1000.0 / s_ppms.freq;
                s_ppms.sum += ms; s_ppms.cnt++; if (ms > s_ppms.mx) s_ppms.mx = ms;
            }
            D3D12_RANGE w = { 0, 0 }; s_ppms.rb->lpVtbl->Unmap(s_ppms.rb, 0, &w);
        }
    }
    l->lpVtbl->EndQuery(l, s_ppms.qh, D3D12_QUERY_TYPE_TIMESTAMP, slot * 2);
    s_ppms.open = 1;
}
static void fsr3_ppms_end(ID3D12GraphicsCommandList* l, const char* what)
{
    (void)what;
    if (s_ppms.st != 1 || !s_ppms.open) return;
    s_ppms.open = 0;
    const unsigned slot = (unsigned)(s_ppms.n & 7u);
    l->lpVtbl->EndQuery(l, s_ppms.qh, D3D12_QUERY_TYPE_TIMESTAMP, slot * 2 + 1);
    l->lpVtbl->ResolveQueryData(l, s_ppms.qh, D3D12_QUERY_TYPE_TIMESTAMP, slot * 2, 2, s_ppms.rb, slot * 16);
    s_ppms.n++;
    const unsigned long long now = fsr3_now_us();
    if (!s_ppms.win_us) s_ppms.win_us = now;
    else if (now - s_ppms.win_us >= 10000000ull) {
        if (s_ppms.cnt)
            fprintf(stderr, "[pp-ms] present section on the GPU: %.3f ms mean, %.3f max over %u frames (%s)\n",
                    s_ppms.sum / s_ppms.cnt, s_ppms.mx, s_ppms.cnt,
                    s_ps5up.fsr1_live && s_ps5up.fsr1_bb ? "FSR 1: EASU + RCAS at the display's size" : "scaling + RCAS");
        s_ppms.sum = 0; s_ppms.mx = 0; s_ppms.cnt = 0; s_ppms.win_us = now;
    }
}

#endif
