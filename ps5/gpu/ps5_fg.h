// AMD FSR 3 frame interpolation on the PS5 (ps5_fg.cpp): AMD FidelityFX SDK 2.4.0's frame interpolation and optical
// flow (MIT, vendored in the game's tree: ps3kit/libs/video/third_party/ffx) on its Vulkan backend, driven directly on
// the VkDevice and VkQueue vkd3d uses (ps5_d3d12.c calls it from its swap chain's Present).
#pragma once

#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PS5_FG_DEBUG_VIEW = 1u << 0,   // FSR's debug view in the generated frame (motion fields, masks)
    PS5_FG_TEAR_LINES = 1u << 1,   // FSR's debug tear lines (a bar that moves every generated frame)
    PS5_FG_RESET_MARKS = 1u << 2,  // FSR's reset indicators
};

typedef struct ps5_fg_frame {
    VkImage color;                 // the real frame: the back buffer, in TRANSFER_SRC_OPTIMAL (its D3D12 PRESENT state)
    VkImage depth;                 // R32_SFLOAT, SHADER_READ_ONLY_OPTIMAL: the scene's depth (0 near, 1 far)
    VkImage motion;                // R16G16_SFLOAT, SHADER_READ_ONLY_OPTIMAL: motion in pixels, previous - current
    unsigned width, height;        // all three's size
    float dt_ms;                   // time since the last real frame
    float cam_near, cam_far, fovy; // the camera (fovy in radians)
    float cam_pos[3], cam_up[3], cam_right[3], cam_fwd[3];
    int reset;                     // the camera cut: no interpolation from the frame before
    unsigned long long frame_id;   // +1 per real frame with generation (a gap resets FSR)
    unsigned flags;                // PS5_FG_*
    unsigned slot;                 // the command buffer's slot (its readbacks are read at ps5_fg_collect(slot))
    float t;                       // where the generated frame sits: 0 the previous real frame, 1 this one (0 = halfway)
    int more;                      // another generated frame of this real frame follows (ps5_fg_record_more): FSR keeps
                                   // the previous real frame as its history until the last one
} ps5_fg_frame;

// The contexts for frames of w x h (back buffers of VK_FORMAT_R8G8B8A8_UNORM). 1: ready. Logs through log_fn.
int ps5_fg_init(VkInstance instance, VkPhysicalDevice physical, VkDevice device, PFN_vkGetInstanceProcAddr gipa,
                unsigned w, unsigned h, void (*log_fn)(const char* line));
// Records the frame interpolation between the previous real frame and f->color into cmd. *out: the generated frame,
// w x h R8G8B8A8_UNORM, opaque (alpha 1), left in TRANSFER_SRC_OPTIMAL. 1: recorded.
int ps5_fg_record(VkCommandBuffer cmd, const ps5_fg_frame* f, VkImage* out);
// Another generated frame between the same two real frames, at f->t (after ps5_fg_record with f->more set, in the same
// command buffer; *out is the same image: copy the previous result out first). Only the interpolation runs again: the
// depth, motion and optical flow are this real frame's. 1: recorded.
int ps5_fg_record_more(VkCommandBuffer cmd, const ps5_fg_frame* f, VkImage* out);
// The GPU has finished the command buffer of this slot (its fence waited): the self-test's and the captures' copies
// recorded into it are read (PS5_FSR3_FG_SELFTEST, PS5_FSR3_FG_SHOT; nothing when they are off).
void ps5_fg_collect(unsigned slot);
// The GPU memory the contexts and their resources use (bytes; 0 before init).
unsigned long long ps5_fg_memory(void);
// Everything freed (the device idle first).
void ps5_fg_shutdown(void);

// --- v00.92: FSR 3's upscaler at the render size (anti-aliasing) -------------------------------------------------
typedef struct ps5_aa_frame {
    VkImage color;                 // the jittered scene, R8G8B8A8_UNORM, SHADER_READ_ONLY_OPTIMAL
    VkImage depth;                 // R32_SFLOAT, SHADER_READ_ONLY_OPTIMAL (0 near, 1 far)
    VkImage motion;                // R16G16_SFLOAT, SHADER_READ_ONLY_OPTIMAL: motion in pixels, previous - current
    VkImage output;                // R8G8B8A8_UNORM, GENERAL: written, left there
    unsigned width, height;        // all four's size
    float jitter_x, jitter_y;      // the scene's sub-pixel offset (pixels)
    float dt_ms, cam_near, cam_far, fovy, sharpness;
    int reset;
    unsigned flags;                // 1: FSR's debug view
} ps5_aa_frame;
// The upscaler's contexts for w x h in and out (made on the calling thread; another size: remade, the GPU idle). 1 ready.
int ps5_aa_init(VkInstance instance, VkPhysicalDevice physical, VkDevice device, PFN_vkGetInstanceProcAddr gipa,
                unsigned w, unsigned h, void (*log_fn)(const char* line));
// Records FSR 3's upscaler into cmd (outside a render pass). 1: recorded.
int ps5_aa_record(VkCommandBuffer cmd, const ps5_aa_frame* f);
void ps5_aa_shutdown(void);

#ifdef __cplusplus
}
#endif
