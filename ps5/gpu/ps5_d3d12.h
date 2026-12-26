// Direct3D 12 on the PS5 (ps5_d3d12.c): vkd3d 2.1 on RADV (mihawk-99/PS5_Mesa, linked into the title), and the DXGI
// factory and swap chain vkd3d lacks, presenting through RADV's VK_KHR_display on VideoOut. The PS5 counterpart of
// ps4-kit's gpu/ps4_d3d12.h (same calls, ps5_ names); D3D12CreateDevice and CreateDXGIFactory* come from it too.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// The function that signals an event handle a D3D12 fence completes (vkd3d's pfn_signal_event). Default: vkd3d-utils'
// vkd3d_signal_event (events from vkd3d_create_event). An app with its own Win32 events sets its signaller.
typedef int (*ps5_d3d12_signal_event_fn)(void* event);
void ps5_d3d12_set_event_signaler(ps5_d3d12_signal_event_fn fn);

// Where the layer's own lines go besides stderr (a title's stderr does not reach klog): a callback, or NULL.
typedef void (*ps5_d3d12_log_fn)(const char* line);
void ps5_d3d12_set_log(ps5_d3d12_log_fn fn);

typedef struct {
    unsigned long long presents;            // Present calls that showed a frame
    unsigned long long dropped;             // Presents with sync interval 0 that found no free image (frame dropped)
    unsigned back_width, back_height;       // the back buffers
    unsigned screen_width, screen_height;   // the display's images (its mode's visible region)
    unsigned refresh_millihz;               // the display mode's refresh rate
} ps5_d3d12_present_stats_t;
void ps5_d3d12_present_stats(ps5_d3d12_present_stats_t* out);

// --- AMD FSR 3 frame generation (ps5_fg.cpp) and FSR 1's display size -------------------------------------------
// The renderer (ps3kit's rsx_fsr3_ps5.h, which declares these itself: keep the two in step) asks for frame generation
// with ps5_d3d12_fg_prepare, makes its depth and motion targets with ps5_d3d12_fg_texture, and before each Present says
// what that Present should do with ps5_d3d12_fg_next. A Present with enable set and everything ready shows a generated
// frame, then this one half a frame interval later (PS5_FSR3_FG_PACE=0: at once; PS5_FSR3_FG_LEAD_US: earlier by
// that much; PS5_FSR3_FG_SHOW=1 only the generated frames, 2 only the real ones, generation still run). With multi 3
// (or PS5_FSR3_FG_MULTI=3) at 120 Hz: two generated frames, a third and two thirds of the way from the last real
// frame, then this one, each shown one refresh; the game is held to a real frame every 3 refreshes (40 a second).
// PS5_FSR3_FG_MULTI=2: always one generated frame (halfway), whatever the renderer asks; 0 or unset: as it asks.
typedef struct {
    unsigned size;                  // sizeof (ps5_d3d12_fg_inputs_t)
    int enable;                     // a generated frame before this one
    int reset;                      // camera cut / first frame: no interpolation from the frame before
    float dt_ms;                    // since the last real frame
    float cam_near, cam_far, fovy;  // fovy in radians
    float cam_pos[3], cam_up[3], cam_right[3], cam_fwd[3];
    void* depth;                    // ID3D12Resource* from ps5_d3d12_fg_texture: R32_FLOAT, 0 near, the back buffers' size
    void* motion;                   // ID3D12Resource* from ps5_d3d12_fg_texture: R16G16_FLOAT pixels, previous - current
    unsigned flags;                 // ps5_fg.h PS5_FG_DEBUG_VIEW | PS5_FG_TEAR_LINES | PS5_FG_RESET_MARKS
    int multi;                      // frames shown per real frame: 0 or 2 one generated + this one; 3 two + this one
} ps5_d3d12_fg_inputs_t;
// 0: not possible (no swap chain, or fewer than 4 display images: the display is not at 120 Hz and PS5_FSR3_FG is not
// set); 1: possible (contexts not made yet or being made); 2: ready; -1: failed.
int ps5_d3d12_fg_status(unsigned* refresh_millihz, unsigned* images);
// Asks for the contexts for w x h frames (made on the pacing thread). 1 asked/ready, 0 not possible, -1 failed.
int ps5_d3d12_fg_prepare(unsigned w, unsigned h);
void ps5_d3d12_fg_next(const ps5_d3d12_fg_inputs_t* in);
// --- v00.92: FSR 3 anti-aliasing (ps5_fg.cpp ps5_aa_*) ------------------------------------------------------------
// FSR 3's upscaler with the render size equal to the output size. The renderer (rsx_fsr3_ps5.h, which declares these
// itself: keep the two in step) jitters its scene draws, copies the scene into a ps5_d3d12_fg_texture, and calls
// SetMarker(PS5_D3D12_AA_MARKER, &inputs, sizeof inputs) on its own command list where the anti-aliased picture is
// wanted: vkd3d calls our recording function there (vkd3d_gowa_set_external_record), which records AMD's passes into
// that list's command buffer and sets *result to 1. ps5_d3d12_aa_prepare makes the contexts on the calling thread
// (the swap chain must exist): 1 ready, 0 not possible yet, -1 failed.
#define PS5_D3D12_AA_MARKER 0x46535233u   // vkd3d.h VKD3D_GOWA_EXTERNAL_RECORD_MARKER
typedef struct {
    unsigned size;                  // sizeof (ps5_d3d12_aa_inputs_t)
    void* color;                    // ps5_d3d12_fg_texture R8G8B8A8_UNORM, NON_PIXEL_SHADER_RESOURCE: the jittered scene
    void* depth;                    // R32_FLOAT, NON_PIXEL_SHADER_RESOURCE (0 near)
    void* motion;                   // R16G16_FLOAT, NON_PIXEL_SHADER_RESOURCE: pixels, previous - current
    void* output;                   // R8G8B8A8_UNORM, UNORDERED_ACCESS: the anti-aliased picture (left there)
    unsigned width, height;         // all four's size
    float jitter_x, jitter_y;       // this scene's sub-pixel offset (pixels; FSR's sign)
    float dt_ms, cam_near, cam_far, fovy;
    float sharpness;                // FSR's RCAS, 0 off .. 1
    int reset;                      // camera cut / first frame: no history
    unsigned flags;                 // 1: FSR's debug view in the output
    int* result;                    // NULL, or set to 1 when recorded and 0 when not (when the marker is called
                                    // synchronously). Not recorded: the output is a plain copy of the scene.
} ps5_d3d12_aa_inputs_t;
int ps5_d3d12_aa_prepare(unsigned w, unsigned h);
// Frames whose output was the plain copy (AMD's pass not recorded) since start.
unsigned long long ps5_d3d12_aa_failures(void);
#if defined(__vkd3d_d3d12_h__)
HRESULT ps5_d3d12_fg_texture(ID3D12Device* device, unsigned w, unsigned h, DXGI_FORMAT format, ID3D12Resource** out);
int ps5_d3d12_display_mode(ID3D12Device* device, unsigned* w, unsigned* h, unsigned* refresh_millihz);
#endif

#ifdef __cplusplus
}
#endif
