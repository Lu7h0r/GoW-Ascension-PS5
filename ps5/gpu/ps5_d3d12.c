// Direct3D 12 on the PS5 (see ps5_d3d12.h): ps4-kit's gpu/ps4_d3d12.c for the PS5.
//
// The device is vkd3d's, made through RADV's own ICD entry point (vk_icdGetInstanceProcAddr: mihawk-99/PS5_Mesa's
// RADV is linked into the title, there is no loader). DXGI is the part vkd3d lacks: a factory that only makes swap
// chains, and a swap chain whose back buffers are images of ours that vkd3d wraps. Their D3D12 PRESENT state is
// mapped to COPY_SOURCE (VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL), so the app's barrier into PRESENT leaves the image
// ready for the blit: Present takes vkd3d's queue (vkd3d_acquire_vk_queue: nothing else submits meanwhile),
// acquires an image of the display's swapchain, blits the back buffer into it, submits and presents, all behind the
// frame's own work on the same queue.
//
// What differs from the PS4 file: the surface is a VK_KHR_display plane on the TV's own mode (RADV's
// wsi_common_videoout.c; the PS4 kit had a headless surface its own WSI showed on VideoOut), so the screen is the
// mode's visible region (3840x2160 on a 4K TV) and the back buffer (any size) is scaled into it; the swapchain's
// format is the surface's, the blit converting; acquire and present are ordered by semaphores (the PS4 kit's WSI
// took none); no ps4-kit runtime hooks (thread names, boot trace).
//
// FSR 3 frame generation (PS5_FSR3_FG, ps5_fg.cpp): when the renderer asks for it (ps5_d3d12_fg_next before
// Present), a Present records AMD's frame interpolation between the last real frame and this one, blits the generated
// frame and the real one into two display images, presents the generated one at once and hands the real one to a
// pacing thread, which presents it half a real-frame interval later (PS5_FSR3_FG_PACE): on a 120 Hz FIFO display the
// two then share the time until the next real frame. Thirds (40 -> 120: PS5_FSR3_FG_MULTI=3 or the renderer's multi 3,
// at 120 Hz): two generated frames, a third and two thirds of the way from the last real frame, and the real one, all
// presented at once; FIFO shows each for one refresh and the next frame's acquire waits for free images, which holds
// the game to a real frame every three refreshes. The display mode is the 119.88 Hz one when the title declares
// high-frame-rate output and the TV takes it (PS5_REFRESH=60: the 59.94 Hz mode, as before).
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <vkd3d.h>  // vkd3d_windows.h, vkd3d_d3d12.h (IUnknown and the D3D12 IIDs: defined in libvkd3d), Vulkan

// The DXGI interface IDs are defined here: nothing in vkd3d defines them.
#undef DEFINE_GUID
#define DEFINE_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
    const GUID name = {l, w1, w2, {b1, b2, b3, b4, b5, b6, b7, b8}}
#include <vkd3d_dxgi1_4.h>
#define PS4KIT_DXGI_DEFINE_LARGE_INTEGER
#include "ps4_dxgi_complete.h"  // ps4-kit gpu/include/d3d: the DXGI structs vkd3d declares without defining

#include "ps5_d3d12.h"
#include "ps5_fg.h"

// RADV's ICD entry (Mesa's vk_icd.c), in the title
PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char* name);
// The Shell's launch splash (the title's sce_sys/pic1.dds) covers the screen until the title hides it; everything
// presented before stays under it (PS5_Vulkan docs/HARDWARE_FINDINGS.md; the PS4 rule too). Hidden once, after the
// first frame is on screen.
int sceSystemServiceHideSplashScreen(void);
HRESULT vkd3d_signal_event(HANDLE event);  // vkd3d-utils (its header would rename D3D12CreateDevice)
// RADV's VideoOut WSI (wsi_common_videoout.c): each flip shown for at least rate + 1 refreshes
int wsi_videoout_set_flip_rate(int rate);
// ps5/kit/ps5_kit.c: the calling thread's name (the lab's thread list, PS5_PIN rules) and priority (256 highest .. 767)
void ps4_kit_name_thread(const char* name);
void ps4_kit_set_thread_priority(int priority);
int ps4_kit_thread_priority(void);

#define MAX_BUFFERS 4u   // D3D12 back buffers
#define MAX_IMAGES 5u    // the display swapchain's images (RADV's: 3 to 5)
#define SLOTS 4u         // command buffers in flight (each with its fence and acquire semaphore)

static ps5_d3d12_log_fn s_log;
void ps5_d3d12_set_log(ps5_d3d12_log_fn fn) { __atomic_store_n(&s_log, fn, __ATOMIC_RELEASE); }

static void say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char* fmt, ...) {
    char line[320];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fprintf(stderr, "[ps5_d3d12] %s\n", line);
    const ps5_d3d12_log_fn log = __atomic_load_n(&s_log, __ATOMIC_ACQUIRE);
    if (log) log(line);
}

static unsigned long long present_now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000ull + (unsigned long long)ts.tv_nsec / 1000u;
}

// --- Events ---------------------------------------------------------------------------------------------

static ps5_d3d12_signal_event_fn s_signal_event;

void ps5_d3d12_set_event_signaler(ps5_d3d12_signal_event_fn fn) { __atomic_store_n(&s_signal_event, fn, __ATOMIC_RELEASE); }

static HRESULT signal_event(HANDLE event) {
    const ps5_d3d12_signal_event_fn fn = __atomic_load_n(&s_signal_event, __ATOMIC_ACQUIRE);
    return fn ? (HRESULT)fn(event) : vkd3d_signal_event(event);
}

// --- The device -----------------------------------------------------------------------------------------

HRESULT __stdcall D3D12CreateDevice(IUnknown* adapter, D3D_FEATURE_LEVEL minimum_feature_level, REFIID iid,
                                    void** device) {
    static const char* const instance_extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME};
    static const char* const device_extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    struct vkd3d_application_info application;
    struct vkd3d_instance_create_info instance_info;
    struct vkd3d_device_create_info device_info;
    (void)adapter;  // the PS5's one GPU

    memset(&application, 0, sizeof application);
    application.type = VKD3D_STRUCTURE_TYPE_APPLICATION_INFO;
    application.application_name = "ps5 d3d12";
    application.engine_name = "ps5 d3d12";
    application.api_version = VKD3D_API_VERSION_2_1;

    memset(&instance_info, 0, sizeof instance_info);
    instance_info.type = VKD3D_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance_info.next = &application;
    instance_info.pfn_signal_event = signal_event;
    instance_info.wchar_size = sizeof(WCHAR);
    instance_info.pfn_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)vk_icdGetInstanceProcAddr;
    instance_info.instance_extensions = instance_extensions;
    instance_info.instance_extension_count = 2;

    memset(&device_info, 0, sizeof device_info);
    device_info.type = VKD3D_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    device_info.minimum_feature_level = minimum_feature_level;
    device_info.instance_create_info = &instance_info;
    device_info.device_extensions = device_extensions;
    device_info.device_extension_count = 1;

    const HRESULT hr = vkd3d_create_device(&device_info, iid, device);
    say("D3D12CreateDevice (feature level %#x): vkd3d on RADV %s (hr %#x)", (unsigned)minimum_feature_level,
        SUCCEEDED(hr) ? "up" : "FAILED", (unsigned)hr);
    return hr;
}

// --- The swap chain -------------------------------------------------------------------------------------

struct vk_fns {
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr;
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties;
    PFN_vkGetPhysicalDeviceDisplayPropertiesKHR GetPhysicalDeviceDisplayPropertiesKHR;
    PFN_vkGetDisplayModePropertiesKHR GetDisplayModePropertiesKHR;
    PFN_vkCreateDisplayPlaneSurfaceKHR CreateDisplayPlaneSurfaceKHR;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR GetPhysicalDeviceSurfaceSupportKHR;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR GetPhysicalDeviceSurfaceCapabilitiesKHR;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR GetPhysicalDeviceSurfaceFormatsKHR;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR GetPhysicalDeviceSurfacePresentModesKHR;   /* optional */
    PFN_vkDestroySurfaceKHR DestroySurfaceKHR;
    PFN_vkCreateSwapchainKHR CreateSwapchainKHR;
    PFN_vkDestroySwapchainKHR DestroySwapchainKHR;
    PFN_vkGetSwapchainImagesKHR GetSwapchainImagesKHR;
    PFN_vkAcquireNextImageKHR AcquireNextImageKHR;
    PFN_vkQueuePresentKHR QueuePresentKHR;
    PFN_vkCreateImage CreateImage;
    PFN_vkDestroyImage DestroyImage;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements;
    PFN_vkAllocateMemory AllocateMemory;
    PFN_vkFreeMemory FreeMemory;
    PFN_vkBindImageMemory BindImageMemory;
    PFN_vkCreateCommandPool CreateCommandPool;
    PFN_vkDestroyCommandPool DestroyCommandPool;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers;
    PFN_vkFreeCommandBuffers FreeCommandBuffers;
    PFN_vkBeginCommandBuffer BeginCommandBuffer;
    PFN_vkEndCommandBuffer EndCommandBuffer;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkCmdBlitImage CmdBlitImage;
    PFN_vkCmdCopyImage CmdCopyImage;
    PFN_vkCmdClearColorImage CmdClearColorImage;
    PFN_vkQueueSubmit QueueSubmit;
    PFN_vkQueueWaitIdle QueueWaitIdle;
    PFN_vkCreateFence CreateFence;
    PFN_vkDestroyFence DestroyFence;
    PFN_vkWaitForFences WaitForFences;
    PFN_vkResetFences ResetFences;
    PFN_vkCreateSemaphore CreateSemaphore;
    PFN_vkDestroySemaphore DestroySemaphore;
    // FSR 3 frame generation (optional: frame generation is off without them)
    PFN_vkGetPhysicalDeviceProperties GetPhysicalDeviceProperties;
    PFN_vkCreateQueryPool CreateQueryPool;
    PFN_vkDestroyQueryPool DestroyQueryPool;
    PFN_vkCmdResetQueryPool CmdResetQueryPool;
    PFN_vkCmdWriteTimestamp CmdWriteTimestamp;
    PFN_vkGetQueryPoolResults GetQueryPoolResults;
};

struct swapchain {
    IDXGISwapChain3 iface;
    LONG refcount;
    IDXGIFactory4* factory;
    ID3D12CommandQueue* queue;
    ID3D12Device* device;
    DXGI_SWAP_CHAIN_DESC1 desc;
    struct vk_fns vk;
    VkDevice vk_device;
    VkSurfaceKHR surface;
    VkSwapchainKHR vk_swapchain;
    uint32_t image_count;
    VkImage images[MAX_IMAGES];
    VkSemaphore presentable[MAX_IMAGES];  // signalled by the blit's submit, waited on by the present of that image
    VkFormat screen_format;               // the swapchain's (the surface's choice)
    uint32_t screen_w, screen_h;          // the display mode's visible region
    uint32_t refresh_millihz;
    VkFormat format;                      // the back buffers' (R8G8B8A8 or B8G8R8A8)
    uint32_t buffer_count;
    VkImage buffers[MAX_BUFFERS];
    VkDeviceMemory memory[MAX_BUFFERS];
    ID3D12Resource* resources[MAX_BUFFERS];
    uint32_t current;     // GetCurrentBackBufferIndex
    VkCommandPool pool;
    VkCommandBuffer cmd[SLOTS];
    VkFence fences[SLOTS];
    VkSemaphore acquired[SLOTS];          // the acquire of the slot's present, waited on by its blit
    uint32_t slot;
    VkOffset3D dst0, dst1;   // where a back buffer lands on the screen (letterboxed when its shape differs)
    int letterbox;
    int output_120;   // the WSI offers 119.88 Hz modes: VideoOut refreshes at 120 Hz, whichever mode is picked
    uint64_t presents, dropped;
    // FSR 3 frame generation: the second display image's acquire per slot, the GPU timestamps of each slot's frame
    // interpolation (2 a slot), the timestamp period
    VkSemaphore acquired2[SLOTS];
    VkSemaphore acquired3[SLOTS];   // the third (thirds: two generated frames and the real one)
    VkQueryPool queries;
    float ts_period_ns;
    int ts_pending[SLOTS];
    VkPhysicalDevice physical;
    VkInstance instance;
};

static pthread_mutex_t s_stats_lock = PTHREAD_MUTEX_INITIALIZER;
static ps5_d3d12_present_stats_t s_stats;

// --- FSR 3 frame generation: state ----------------------------------------------------------------------------
// One swap chain at a time (the game's). The lock orders every present: a real frame the pacing thread still holds
// is presented before anything that comes after it, and two threads never present at once (lock first, then vkd3d's
// queue).
#define FG_TEXTURES 8
static struct {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    struct swapchain* sc;          // the live swap chain
    int thread_on;
    // the renderer's word for the next Present (ps5_d3d12_fg_next)
    int next_valid;
    ps5_d3d12_fg_inputs_t next;
    // the contexts (made on the pacing thread: pipelines take a while to compile)
    volatile int init_state;       // 0 not asked, 1 asked, 2 ready, -1 failed
    unsigned init_w, init_h;
    // the real frame held for its time
    int pending;
    uint32_t pending_image;
    unsigned long long due_us, last_real_us, last_gen_us;
    double interval_us;            // the real frames' interval, smoothed
    unsigned long long frame_id;
    int pace;                      // PS5_FSR3_FG_PACE: 1 halfway (default), 0 at once after the generated frame
    long lead_us;                  // PS5_FSR3_FG_LEAD_US: present the real frame this much before its halfway point
    int show;                      // PS5_FSR3_FG_SHOW: 0 both, 1 generated frames only, 2 real frames only
    int show_reset;                // PS5_FSR3_FG_SHOW_RESET: a generated frame on a reset too (a test)
    int multi;                     // PS5_FSR3_FG_MULTI: 0 as the renderer asks (default), 2 always halfway, 3 thirds
    // the textures the renderer made for depth and motion (ID3D12Resource wrapping our images)
    struct { void* res; VkImage image; VkDeviceMemory mem; unsigned w, h; } tex[FG_TEXTURES];
    // the window's counts (logged every 5 s)
    unsigned long long win0_us;
    unsigned win_real, win_gen, win_plain, win_fail, win_flushed, win_late, win_reset, win_thirds;
    double win_gpu_ms, win_gpu_max, win_late_us_max, win_wait_ms;
    unsigned win_gpu_n;
} s_fg = {.lock = PTHREAD_MUTEX_INITIALIZER, .cond = PTHREAD_COND_INITIALIZER};

static long fg_env_long(const char* name, long dflt) {
    const char* e = getenv(name);
    return e && e[0] ? strtol(e, NULL, 10) : dflt;
}

void ps5_d3d12_present_stats(ps5_d3d12_present_stats_t* out) {
    pthread_mutex_lock(&s_stats_lock);
    *out = s_stats;
    pthread_mutex_unlock(&s_stats_lock);
}

static struct swapchain* impl_from_swapchain(IDXGISwapChain3* iface) {
    return CONTAINING_RECORD(iface, struct swapchain, iface);
}

static int is_swapchain_iid(REFIID iid) {
    return IsEqualGUID(iid, &IID_IUnknown) || IsEqualGUID(iid, &IID_IDXGIObject) ||
           IsEqualGUID(iid, &IID_IDXGIDeviceSubObject) || IsEqualGUID(iid, &IID_IDXGISwapChain) ||
           IsEqualGUID(iid, &IID_IDXGISwapChain1) || IsEqualGUID(iid, &IID_IDXGISwapChain2) ||
           IsEqualGUID(iid, &IID_IDXGISwapChain3);
}

static HRESULT STDMETHODCALLTYPE sc_QueryInterface(IDXGISwapChain3* iface, REFIID iid, void** out) {
    if (is_swapchain_iid(iid)) {
        iface->lpVtbl->AddRef(iface);
        *out = iface;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE sc_AddRef(IDXGISwapChain3* iface) {
    return (ULONG)__atomic_add_fetch(&impl_from_swapchain(iface)->refcount, 1, __ATOMIC_ACQ_REL);
}

static void swapchain_destroy(struct swapchain* sc) {
    pthread_mutex_lock(&s_fg.lock);   // FSR 3 frame generation: nothing of this swap chain is presented any more
    if (s_fg.sc == sc) {
        s_fg.pending = 0;
        s_fg.sc = NULL;
    }
    pthread_mutex_unlock(&s_fg.lock);
    if (sc->queue && sc->vk.QueueWaitIdle) {
        const VkQueue q = vkd3d_acquire_vk_queue(sc->queue);
        sc->vk.QueueWaitIdle(q);
        vkd3d_release_vk_queue(sc->queue);
    }
    for (uint32_t i = 0; i < MAX_BUFFERS; i++) {
        if (sc->resources[i]) vkd3d_resource_decref(sc->resources[i]);
        if (sc->buffers[i]) sc->vk.DestroyImage(sc->vk_device, sc->buffers[i], NULL);
        if (sc->memory[i]) sc->vk.FreeMemory(sc->vk_device, sc->memory[i], NULL);
    }
    for (uint32_t i = 0; i < SLOTS; i++) {
        if (sc->fences[i]) sc->vk.DestroyFence(sc->vk_device, sc->fences[i], NULL);
        if (sc->acquired[i]) sc->vk.DestroySemaphore(sc->vk_device, sc->acquired[i], NULL);
        if (sc->acquired2[i]) sc->vk.DestroySemaphore(sc->vk_device, sc->acquired2[i], NULL);
        if (sc->acquired3[i]) sc->vk.DestroySemaphore(sc->vk_device, sc->acquired3[i], NULL);
    }
    if (sc->queries && sc->vk.DestroyQueryPool) sc->vk.DestroyQueryPool(sc->vk_device, sc->queries, NULL);
    for (uint32_t i = 0; i < MAX_IMAGES; i++)
        if (sc->presentable[i]) sc->vk.DestroySemaphore(sc->vk_device, sc->presentable[i], NULL);
    if (sc->pool) sc->vk.DestroyCommandPool(sc->vk_device, sc->pool, NULL);
    if (sc->vk_swapchain) sc->vk.DestroySwapchainKHR(sc->vk_device, sc->vk_swapchain, NULL);
    if (sc->surface) {
        const VkInstance instance = vkd3d_instance_get_vk_instance(vkd3d_instance_from_device(sc->device));
        sc->vk.DestroySurfaceKHR(instance, sc->surface, NULL);
    }
    if (sc->device) sc->device->lpVtbl->Release(sc->device);
    if (sc->queue) sc->queue->lpVtbl->Release(sc->queue);
    if (sc->factory) sc->factory->lpVtbl->Release(sc->factory);
    free(sc);
}

static ULONG STDMETHODCALLTYPE sc_Release(IDXGISwapChain3* iface) {
    struct swapchain* sc = impl_from_swapchain(iface);
    const LONG n = __atomic_sub_fetch(&sc->refcount, 1, __ATOMIC_ACQ_REL);
    if (!n) swapchain_destroy(sc);
    return (ULONG)n;
}

static HRESULT STDMETHODCALLTYPE sc_SetPrivateData(IDXGISwapChain3* iface, REFGUID name, UINT size, const void* data) {
    (void)iface; (void)name; (void)size; (void)data;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_GetPrivateDataInterface(IDXGISwapChain3* iface, REFGUID name, const IUnknown* unknown) {
    (void)iface; (void)name; (void)unknown;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_GetPrivateData(IDXGISwapChain3* iface, REFGUID name, UINT* size, void* data) {
    (void)iface; (void)name; (void)data;
    if (size) *size = 0;
    return DXGI_ERROR_NOT_FOUND;
}
static HRESULT STDMETHODCALLTYPE sc_GetParent(IDXGISwapChain3* iface, REFIID iid, void** parent) {
    struct swapchain* sc = impl_from_swapchain(iface);
    return sc->factory->lpVtbl->QueryInterface(sc->factory, iid, parent);
}
static HRESULT STDMETHODCALLTYPE sc_GetDevice(IDXGISwapChain3* iface, REFIID iid, void** device) {
    struct swapchain* sc = impl_from_swapchain(iface);
    return sc->device->lpVtbl->QueryInterface(sc->device, iid, device);
}

// Records the blit of src (a back buffer's size and format, in TRANSFER_SRC_OPTIMAL: a back buffer's PRESENT state, or
// frame generation's output) into swapchain image `image` (from UNDEFINED to PRESENT_SRC).
static void record_blit_from(struct swapchain* sc, VkCommandBuffer cmd, VkImage src, uint32_t image);
static void record_blit(struct swapchain* sc, VkCommandBuffer cmd, uint32_t buffer, uint32_t image) {
    record_blit_from(sc, cmd, sc->buffers[buffer], image);
}
static void record_blit_from(struct swapchain* sc, VkCommandBuffer cmd, VkImage src, uint32_t image) {
    VkImageMemoryBarrier barrier;
    memset(&barrier, 0, sizeof barrier);
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcAccessMask = 0;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = sc->images[image];
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    sc->vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0,
                              NULL, 1, &barrier);
    const VkImageSubresourceLayers layers = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    if (sc->letterbox) {
        const VkClearColorValue black = {{0.0f, 0.0f, 0.0f, 1.0f}};
        sc->vk.CmdClearColorImage(cmd, sc->images[image], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1,
                                  &barrier.subresourceRange);
        VkMemoryBarrier order;
        memset(&order, 0, sizeof order);
        order.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        order.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        order.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        sc->vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &order, 0,
                                  NULL, 0, NULL);
    }
    if (!sc->letterbox && sc->desc.Width == sc->screen_w && sc->desc.Height == sc->screen_h &&
        sc->format == sc->screen_format) {
        VkImageCopy copy;
        memset(&copy, 0, sizeof copy);
        copy.srcSubresource = layers;
        copy.dstSubresource = layers;
        copy.extent.width = sc->screen_w;
        copy.extent.height = sc->screen_h;
        copy.extent.depth = 1;
        sc->vk.CmdCopyImage(cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sc->images[image],
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    } else {
        VkImageBlit blit;
        memset(&blit, 0, sizeof blit);
        blit.srcSubresource = layers;
        blit.srcOffsets[1].x = (int32_t)sc->desc.Width;
        blit.srcOffsets[1].y = (int32_t)sc->desc.Height;
        blit.srcOffsets[1].z = 1;
        blit.dstSubresource = layers;
        blit.dstOffsets[0] = sc->dst0;
        blit.dstOffsets[1] = sc->dst1;
        sc->vk.CmdBlitImage(cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sc->images[image],
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    }
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    sc->vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0,
                              NULL, 1, &barrier);
}

// Every Present's counts, for ps5_d3d12_present_stats (an app's watchdog reads them: a frozen game is one whose
// count stands still).
static void publish_counts(const struct swapchain* sc) {
    pthread_mutex_lock(&s_stats_lock);
    s_stats.presents = sc->presents;
    s_stats.dropped = sc->dropped;
    pthread_mutex_unlock(&s_stats_lock);
}

static HRESULT present_plain(struct swapchain* sc, UINT sync_interval);
static HRESULT present_fg(struct swapchain* sc, const ps5_d3d12_fg_inputs_t* in);
static void fg_flush_locked(int at_once);
static int fg_usable(struct swapchain* sc, const ps5_d3d12_fg_inputs_t* in);
static void fg_collect_ts(struct swapchain* sc, uint32_t slot);
static void fg_window_log(void);

static HRESULT STDMETHODCALLTYPE sc_Present(IDXGISwapChain3* iface, UINT sync_interval, UINT flags) {
    struct swapchain* sc = impl_from_swapchain(iface);
    if (flags & DXGI_PRESENT_TEST) return S_OK;
    pthread_mutex_lock(&s_fg.lock);
    // FSR 3 frame generation: the renderer's word for this frame (taken whatever happens: it is for this Present)
    ps5_d3d12_fg_inputs_t in;
    const int have_in = s_fg.next_valid;
    if (have_in) in = s_fg.next;
    s_fg.next_valid = 0;
    fg_flush_locked(1);   // a real frame still held for its time goes first
    HRESULT hr;
    if (have_in && in.enable && sync_interval && fg_usable(sc, &in)) hr = present_fg(sc, &in);
    else {
        hr = present_plain(sc, sync_interval);
        if (s_fg.thread_on) s_fg.win_plain++;
        s_fg.last_real_us = 0;   // the next generated frame's interval starts again (no gap in the average)
    }
    if (s_fg.thread_on) fg_window_log();
    pthread_mutex_unlock(&s_fg.lock);
    return hr;
}

static HRESULT present_plain(struct swapchain* sc, UINT sync_interval) {
    const uint32_t buffer = sc->current;
    sc->current = (sc->current + 1) % sc->buffer_count;   // (as DXGI: the index moves on whatever happens)

    // the slot's last submit is done: its command buffer and acquire semaphore are free again
    const uint32_t slot = sc->slot;
    const unsigned long long t0 = present_now_us();
    sc->vk.WaitForFences(sc->vk_device, 1, &sc->fences[slot], VK_TRUE, UINT64_MAX);
    fg_collect_ts(sc, slot);   // FSR 3 frame generation: the slot's last frame interpolation's GPU time
    const unsigned long long t1 = present_now_us();

    const VkQueue queue = vkd3d_acquire_vk_queue(sc->queue);
    const unsigned long long t2 = present_now_us();
    uint32_t image = 0;
    // sync interval 0: no wait for an image still on screen; the frame is dropped instead
    VkResult vr = sc->vk.AcquireNextImageKHR(sc->vk_device, sc->vk_swapchain, sync_interval ? UINT64_MAX : 0,
                                             sc->acquired[slot], VK_NULL_HANDLE, &image);
    const unsigned long long t3 = present_now_us();
    if (vr == VK_NOT_READY || vr == VK_TIMEOUT) {
        vkd3d_release_vk_queue(sc->queue);
        sc->dropped++;
        publish_counts(sc);
        return S_OK;
    }
    if ((vr != VK_SUCCESS && vr != VK_SUBOPTIMAL_KHR) || image >= sc->image_count) {
        vkd3d_release_vk_queue(sc->queue);
        say("Present: vkAcquireNextImageKHR failed (%d)", (int)vr);
        return DXGI_ERROR_DEVICE_REMOVED;
    }
    sc->slot = (slot + 1) % SLOTS;
    sc->vk.ResetFences(sc->vk_device, 1, &sc->fences[slot]);
    VkCommandBufferBeginInfo begin;
    memset(&begin, 0, sizeof begin);
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    sc->vk.BeginCommandBuffer(sc->cmd[slot], &begin);
    record_blit(sc, sc->cmd[slot], buffer, image);
    sc->vk.EndCommandBuffer(sc->cmd[slot]);
    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit;
    memset(&submit, 0, sizeof submit);
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &sc->acquired[slot];
    submit.pWaitDstStageMask = &wait_stage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &sc->cmd[slot];
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &sc->presentable[image];
    vr = sc->vk.QueueSubmit(queue, 1, &submit, sc->fences[slot]);
    const unsigned long long t4 = present_now_us();
    if (vr == VK_SUCCESS) {
        VkPresentInfoKHR present;
        memset(&present, 0, sizeof present);
        present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &sc->presentable[image];
        present.swapchainCount = 1;
        present.pSwapchains = &sc->vk_swapchain;
        present.pImageIndices = &image;
        vr = sc->vk.QueuePresentKHR(queue, &present);
    }
    vkd3d_release_vk_queue(sc->queue);
    {   // where a Present's time goes: the first 30, then any over 50 ms (at most two lines a second)
        const unsigned long long t5 = present_now_us();
        static unsigned long long last_line_us;
        static unsigned lines_this_second;
        const unsigned long long total = t5 - t0;
        if (sc->presents < 30 || total > 50000) {
            if (t5 - last_line_us > 1000000) {
                last_line_us = t5;
                lines_this_second = 0;
            }
            if (sc->presents < 30 || lines_this_second++ < 2)
                say("present %llu (sync %u): %.1f ms = fence %.1f, queue lock %.1f, acquire %.1f, record+submit %.1f, "
                    "present %.1f", (unsigned long long)sc->presents, sync_interval, total / 1000.0, (t1 - t0) / 1000.0,
                    (t2 - t1) / 1000.0, (t3 - t2) / 1000.0, (t4 - t3) / 1000.0, (t5 - t4) / 1000.0);
        }
    }
    if (vr != VK_SUCCESS && vr != VK_SUBOPTIMAL_KHR) {
        say("Present: submit/present failed (%d)", (int)vr);
        return DXGI_ERROR_DEVICE_REMOVED;
    }
    sc->presents++;
    publish_counts(sc);
    static int splash_hidden;
    if (!__atomic_exchange_n(&splash_hidden, 1, __ATOMIC_ACQ_REL))
        say("the launch splash hidden after the first frame (sceSystemServiceHideSplashScreen %#x)",
            (unsigned)sceSystemServiceHideSplashScreen());
    return S_OK;
}

// --- FSR 3 frame generation: Present, pacing ---------------------------------------------------------------------
static void fg_log(const char* line) { say("fg: %s", line); }

static VkImage fg_tex_image(void* res, unsigned* w, unsigned* h) {
    for (int i = 0; i < FG_TEXTURES; i++)
        if (s_fg.tex[i].res && s_fg.tex[i].res == res) {
            *w = s_fg.tex[i].w;
            *h = s_fg.tex[i].h;
            return s_fg.tex[i].image;
        }
    return VK_NULL_HANDLE;
}

// The slot's frame interpolation time on the GPU (its fence has passed).
static void fg_collect_ts(struct swapchain* sc, uint32_t slot) {
    if (s_fg.init_state == 2) ps5_fg_collect(slot);   // the slot's self-test and capture copies (when asked for)
    if (!sc->ts_pending[slot] || !sc->queries) return;
    sc->ts_pending[slot] = 0;
    uint64_t t[2] = {0, 0};
    if (sc->vk.GetQueryPoolResults(sc->vk_device, sc->queries, slot * 2u, 2, sizeof t, t, sizeof t[0],
                                   VK_QUERY_RESULT_64_BIT) != VK_SUCCESS || t[1] <= t[0])
        return;
    const double ms = (double)(t[1] - t[0]) * sc->ts_period_ns / 1e6;
    if (ms > 1000.0) return;
    s_fg.win_gpu_ms += ms;
    s_fg.win_gpu_n++;
    if (ms > s_fg.win_gpu_max) s_fg.win_gpu_max = ms;
}

// Whether this Present can generate a frame: the contexts are made, the inputs are the swap chain's size and ours.
static int fg_usable(struct swapchain* sc, const ps5_d3d12_fg_inputs_t* in) {
    if (s_fg.init_state != 2 || s_fg.sc != sc || in->size != sizeof *in || sc->image_count < 4) return 0;
    unsigned dw = 0, dh = 0, mw = 0, mh = 0;
    if (!fg_tex_image(in->depth, &dw, &dh) || !fg_tex_image(in->motion, &mw, &mh)) return 0;
    return dw == sc->desc.Width && dh == sc->desc.Height && mw == dw && mh == dh && s_fg.init_w == dw && s_fg.init_h == dh;
}

// Presents image (its blit submitted) on the queue; under s_fg.lock, the vkd3d queue taken here.
static VkResult fg_queue_present(struct swapchain* sc, uint32_t image) {
    VkPresentInfoKHR present;
    memset(&present, 0, sizeof present);
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &sc->presentable[image];
    present.swapchainCount = 1;
    present.pSwapchains = &sc->vk_swapchain;
    present.pImageIndices = &image;
    const VkQueue queue = vkd3d_acquire_vk_queue(sc->queue);
    const VkResult vr = sc->vk.QueuePresentKHR(queue, &present);
    vkd3d_release_vk_queue(sc->queue);
    if (vr == VK_SUCCESS || vr == VK_SUBOPTIMAL_KHR) {
        sc->presents++;
        publish_counts(sc);
    } else {
        say("fg: present of the held real frame failed (%d)", (int)vr);
    }
    return vr;
}

// The real frame held for its time, presented now (at_once: something comes after it). Under s_fg.lock.
static void fg_flush_locked(int at_once) {
    if (!s_fg.pending || !s_fg.sc) {
        s_fg.pending = 0;
        return;
    }
    s_fg.pending = 0;
    const unsigned long long now = present_now_us();
    if (at_once && now < s_fg.due_us) s_fg.win_flushed++;
    else if (now > s_fg.due_us + 2000) {
        s_fg.win_late++;
        if ((double)(now - s_fg.due_us) > s_fg.win_late_us_max) s_fg.win_late_us_max = (double)(now - s_fg.due_us);
    }
    fg_queue_present(s_fg.sc, s_fg.pending_image);
}

// The pacing thread: makes the contexts when asked (pipelines compile for a while: not on the game's thread), then
// presents each held real frame at its time (nanosleep to PS5_FSR3_FG_SPIN_US before it, then a spin).
static void* fg_thread(void* arg) {
    (void)arg;
    const long spin_us = fg_env_long("PS5_FSR3_FG_SPIN_US", 300);
    ps4_kit_name_thread("fsr3 fg pacer");
    {   // above its creator (the renderer's thread) by PS5_FSR3_FG_PRIO_UP (default 32): it wakes for a present on time
        const int p = ps4_kit_thread_priority();
        const long up = fg_env_long("PS5_FSR3_FG_PRIO_UP", 32);
        if (p >= 256 && up > 0) ps4_kit_set_thread_priority(p - (int)up < 256 ? 256 : p - (int)up);
        say("fg: pacing thread at priority %d (its creator's %d)", ps4_kit_thread_priority(), p);
    }
    pthread_mutex_lock(&s_fg.lock);
    for (;;) {
        if (s_fg.init_state == 1 && s_fg.sc) {
            struct swapchain* sc = s_fg.sc;
            const unsigned w = s_fg.init_w, h = s_fg.init_h;
            pthread_mutex_unlock(&s_fg.lock);
            const unsigned long long t0 = present_now_us();
            const int ok = ps5_fg_init(sc->instance, sc->physical, sc->vk_device,
                                       (PFN_vkGetInstanceProcAddr)vk_icdGetInstanceProcAddr, w, h, fg_log);
            say("fg: contexts %s in %.0f ms (%ux%u)", ok ? "made" : "NOT made: frame generation off",
                (present_now_us() - t0) / 1000.0, w, h);
            pthread_mutex_lock(&s_fg.lock);
            s_fg.init_state = ok ? 2 : -1;
            continue;
        }
        if (!s_fg.pending) {
            pthread_cond_wait(&s_fg.cond, &s_fg.lock);
            continue;
        }
        const unsigned long long now = present_now_us();
        if (now + (unsigned long long)spin_us < s_fg.due_us) {   // sleep (the lock free) to the spin's start
            const unsigned long long sleep_us = s_fg.due_us - now - (unsigned long long)spin_us;
            pthread_mutex_unlock(&s_fg.lock);
            struct timespec ts;
            ts.tv_sec = (time_t)(sleep_us / 1000000ull);
            ts.tv_nsec = (long)(sleep_us % 1000000ull) * 1000;
            nanosleep(&ts, NULL);
            pthread_mutex_lock(&s_fg.lock);
            continue;   // a Present may have taken it meanwhile
        }
        while (present_now_us() < s_fg.due_us) __builtin_ia32_pause();
        fg_flush_locked(0);
    }
    return NULL;
}

static void fg_window_log(void) {
    const unsigned long long now = present_now_us();
    if (!s_fg.win0_us) {
        s_fg.win0_us = now;
        return;
    }
    if (now - s_fg.win0_us < 5000000ull) return;
    const double sec = (now - s_fg.win0_us) / 1e6;
    say("fg per 5s: %.1f real frames/s with generation (%.1f in thirds), %.1f generated/s shown, %.1f plain/s, %u failed; "
        "FSR on the GPU "
        "%.2f ms mean, %.2f max (%u timed); real frame shown %.1f ms after the generated one (interval %.1f ms), "
        "%u presented early (next frame came first), %u late (up to %.1f ms); %u resets (no generated frame); "
        "acquire+fence %.1f ms/s; %.1f MiB",
        s_fg.win_real / sec, s_fg.win_thirds / sec, s_fg.win_gen / sec, s_fg.win_plain / sec, s_fg.win_fail,
        s_fg.win_gpu_n ? s_fg.win_gpu_ms / s_fg.win_gpu_n : 0.0, s_fg.win_gpu_max, s_fg.win_gpu_n,
        s_fg.pace ? s_fg.interval_us / 2000.0 - s_fg.lead_us / 1000.0 : 0.0, s_fg.interval_us / 1000.0, s_fg.win_flushed,
        s_fg.win_late, s_fg.win_late_us_max / 1000.0, s_fg.win_reset, s_fg.win_wait_ms / sec, ps5_fg_memory() / (1024.0 * 1024.0));
    s_fg.win0_us = now;
    s_fg.win_real = s_fg.win_gen = s_fg.win_plain = s_fg.win_fail = s_fg.win_flushed = s_fg.win_late = s_fg.win_reset = 0;
    s_fg.win_thirds = 0;
    s_fg.win_gpu_ms = s_fg.win_gpu_max = s_fg.win_late_us_max = s_fg.win_wait_ms = 0.0;
    s_fg.win_gpu_n = 0;
}

// Thirds (two generated frames a real frame): the renderer's multi 3 (the quick menu) at 120 Hz, or PS5_FSR3_FG_MULTI=3
// at any refresh (at 60 Hz a test: a real frame every 3 refreshes, 20 a second); with the five display images it
// needs (one on screen, three a real frame, one spare). PS5_FSR3_FG_MULTI=2: never.
static int fg_thirds(const struct swapchain* sc, const ps5_d3d12_fg_inputs_t* in) {
    if (sc->image_count < 5) return 0;
    if (s_fg.multi) return s_fg.multi == 3;
    if (in->multi != 3) return 0;
    if (sc->refresh_millihz >= 100000) return 1;
    static int told;
    if (!told) {
        told = 1;
        say("fg: 40 -> 120 asked, but the display runs at %.2f Hz: one generated frame a real frame instead",
            sc->refresh_millihz / 1000.0);
    }
    return 0;
}

// A real frame with generated ones before it. Under s_fg.lock. Halfway (the default): one generated frame, presented
// at once, and the real one held for the pacing thread half a real-frame interval later. Thirds (fg_thirds): two
// generated frames, a third and two thirds of the way from the last real frame, and the real one, all presented at
// once: FIFO shows each for one refresh, and the next real frame's acquire (three images) waits until the second
// generated frame is on screen, which holds the game to a real frame every three refreshes (40 a second at 119.88 Hz)
// with the three evenly spaced; a game slower than that shows its real frame an extra refresh.
static HRESULT present_fg(struct swapchain* sc, const ps5_d3d12_fg_inputs_t* in) {
    const uint32_t buffer = sc->current;
    sc->current = (sc->current + 1) % sc->buffer_count;
    const uint32_t slot = sc->slot;
    const unsigned long long t0 = present_now_us();
    sc->vk.WaitForFences(sc->vk_device, 1, &sc->fences[slot], VK_TRUE, UINT64_MAX);
    fg_collect_ts(sc, slot);
    const VkQueue queue = vkd3d_acquire_vk_queue(sc->queue);
    const int thirds = fg_thirds(sc, in);
    // PS5_FSR3_FG_SHOW: 0 both frames, 1 generated only, 2 real only (the generation still runs: its cost). A reset
    // (camera cut, first frame after generation came on or paused) runs FSR to seed its history but shows no
    // generated frame: there is nothing to interpolate from (PS5_FSR3_FG_SHOW_RESET=1: shown anyway, a test).
    const int skip_gen = in->reset && s_fg.show != 1 && !s_fg.show_reset;
    const int show_gen = s_fg.show != 2 && !skip_gen, show_real = s_fg.show != 1;
    if (skip_gen) s_fg.win_reset++;
    const int n_gen = show_gen ? (thirds ? 2 : 1) : 0;
    const int n_img = n_gen + show_real;   // display images: the generated ones first, then the real one
    const VkSemaphore acq[3] = {sc->acquired[slot], sc->acquired2[slot], sc->acquired3[slot]};
    uint32_t images[3] = {0, 0, 0};
    VkResult vr = VK_SUCCESS;
    for (int k = 0; k < n_img && (vr == VK_SUCCESS || vr == VK_SUBOPTIMAL_KHR); k++)
        vr = sc->vk.AcquireNextImageKHR(sc->vk_device, sc->vk_swapchain, UINT64_MAX, acq[k], VK_NULL_HANDLE, &images[k]);
    int bad = vr != VK_SUCCESS && vr != VK_SUBOPTIMAL_KHR;
    for (int k = 0; k < n_img; k++) bad |= images[k] >= sc->image_count;
    if (bad) {
        vkd3d_release_vk_queue(sc->queue);
        say("fg: vkAcquireNextImageKHR failed (%d)", (int)vr);
        return DXGI_ERROR_DEVICE_REMOVED;
    }
    const unsigned long long t1 = present_now_us();
    s_fg.win_wait_ms += (t1 - t0) / 1000.0;
    sc->slot = (slot + 1) % SLOTS;
    sc->vk.ResetFences(sc->vk_device, 1, &sc->fences[slot]);
    VkCommandBufferBeginInfo begin;
    memset(&begin, 0, sizeof begin);
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkCommandBuffer cmd = sc->cmd[slot];
    sc->vk.BeginCommandBuffer(cmd, &begin);
    {   // everything submitted before (the frame, its depth and motion) is written and visible to what follows
        VkMemoryBarrier mb;
        memset(&mb, 0, sizeof mb);
        mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        sc->vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb,
                                  0, NULL, 0, NULL);
    }
    if (sc->queries) {
        sc->vk.CmdResetQueryPool(cmd, sc->queries, slot * 2u, 2);
        sc->vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, sc->queries, slot * 2u);
    }
    ps5_fg_frame f;
    memset(&f, 0, sizeof f);
    unsigned tw = 0, th = 0;
    f.color = sc->buffers[buffer];
    f.depth = fg_tex_image(in->depth, &tw, &th);
    f.motion = fg_tex_image(in->motion, &tw, &th);
    f.width = sc->desc.Width;
    f.height = sc->desc.Height;
    f.dt_ms = in->dt_ms;
    f.cam_near = in->cam_near;
    f.cam_far = in->cam_far;
    f.fovy = in->fovy;
    for (int k = 0; k < 3; k++) {
        f.cam_pos[k] = in->cam_pos[k];
        f.cam_up[k] = in->cam_up[k];
        f.cam_right[k] = in->cam_right[k];
        f.cam_fwd[k] = in->cam_fwd[k];
    }
    f.reset = in->reset;
    f.frame_id = ++s_fg.frame_id;
    f.flags = in->flags;
    f.slot = slot;
    f.t = thirds ? 1.0f / 3.0f : 0.0f;   // 0: halfway
    f.more = thirds && !in->reset;        // a reset's one interpolation only seeds FSR's history (nothing shown)
    VkImage gen = VK_NULL_HANDLE;
    const int made = ps5_fg_record(cmd, &f, &gen);
    if (!made) s_fg.win_fail++;
    if (n_gen >= 1) record_blit_from(sc, cmd, made ? gen : sc->buffers[buffer], images[0]);   // (failed: the real frame)
    if (f.more && made) {   // the second generated frame, two thirds of the way (the same output: copied out above)
        f.t = 2.0f / 3.0f;
        f.more = 0;
        const int made2 = ps5_fg_record_more(cmd, &f, &gen);
        if (!made2) s_fg.win_fail++;
        if (n_gen >= 2) record_blit_from(sc, cmd, made2 ? gen : sc->buffers[buffer], images[1]);
    } else if (n_gen >= 2) {
        record_blit_from(sc, cmd, sc->buffers[buffer], images[1]);
    }
    if (sc->queries) {   // (both interpolations and the first copy)
        sc->vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, sc->queries, slot * 2u + 1u);
        sc->ts_pending[slot] = made;
    }
    if (show_real) record_blit(sc, cmd, buffer, images[n_gen]);
    sc->vk.EndCommandBuffer(cmd);
    const VkPipelineStageFlags wait_stage[3] = {VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                                VK_PIPELINE_STAGE_TRANSFER_BIT};
    VkSemaphore signals[3];
    for (int k = 0; k < n_img; k++) signals[k] = sc->presentable[images[k]];
    VkSubmitInfo submit;
    memset(&submit, 0, sizeof submit);
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = (uint32_t)n_img;   // one acquire for each image shown
    submit.pWaitSemaphores = acq;
    submit.pWaitDstStageMask = wait_stage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    submit.signalSemaphoreCount = (uint32_t)n_img;
    submit.pSignalSemaphores = signals;
    vr = sc->vk.QueueSubmit(queue, 1, &submit, sc->fences[slot]);
    vkd3d_release_vk_queue(sc->queue);
    if (vr != VK_SUCCESS) {
        say("fg: submit failed (%d)", (int)vr);
        return DXGI_ERROR_DEVICE_REMOVED;
    }
    s_fg.win_real++;
    if (thirds) s_fg.win_thirds++;
    const unsigned long long now = present_now_us();
    if (s_fg.last_real_us) {   // the real frames' interval (a hitch is not let in whole)
        double d = (double)(now - s_fg.last_real_us);
        if (d > 60000.0) d = 60000.0;
        s_fg.interval_us = s_fg.interval_us > 0.0 ? 0.85 * s_fg.interval_us + 0.15 * d : d;
    }
    s_fg.last_real_us = now;
    if (thirds) {   // all at once, in order: FIFO gives each one refresh
        for (int k = 0; k < n_img; k++)
            if ((vr = fg_queue_present(sc, images[k])) != VK_SUCCESS && vr != VK_SUBOPTIMAL_KHR)
                return DXGI_ERROR_DEVICE_REMOVED;
        s_fg.win_gen += (unsigned)n_gen;
        if (n_gen) s_fg.last_gen_us = now;
        return S_OK;
    }
    if (show_gen) {
        if ((vr = fg_queue_present(sc, images[0])) != VK_SUCCESS && vr != VK_SUBOPTIMAL_KHR) return DXGI_ERROR_DEVICE_REMOVED;
        s_fg.win_gen++;
        s_fg.last_gen_us = now;
    }
    if (show_real) {
        const double half = s_fg.interval_us / 2.0 - (double)s_fg.lead_us;
        if (!show_gen || !s_fg.pace || half < 1000.0) {
            if ((vr = fg_queue_present(sc, images[n_gen])) != VK_SUCCESS && vr != VK_SUBOPTIMAL_KHR) return DXGI_ERROR_DEVICE_REMOVED;
        } else {   // held for the pacing thread: halfway to the next real frame
            s_fg.pending = 1;
            s_fg.pending_image = images[n_gen];
            s_fg.due_us = now + (unsigned long long)(half < 50000.0 ? half : 50000.0);
            pthread_cond_signal(&s_fg.cond);
        }
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE sc_GetBuffer(IDXGISwapChain3* iface, UINT index, REFIID iid, void** surface) {
    struct swapchain* sc = impl_from_swapchain(iface);
    if (index >= sc->buffer_count || !sc->resources[index]) return DXGI_ERROR_INVALID_CALL;
    return sc->resources[index]->lpVtbl->QueryInterface(sc->resources[index], iid, surface);
}
static HRESULT STDMETHODCALLTYPE sc_SetFullscreenState(IDXGISwapChain3* iface, BOOL fullscreen, IDXGIOutput* target) {
    (void)iface; (void)fullscreen; (void)target;
    return S_OK;  // always the whole screen
}
static HRESULT STDMETHODCALLTYPE sc_GetFullscreenState(IDXGISwapChain3* iface, BOOL* fullscreen, IDXGIOutput** target) {
    (void)iface;
    if (fullscreen) *fullscreen = TRUE;
    if (target) *target = NULL;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_GetDesc(IDXGISwapChain3* iface, DXGI_SWAP_CHAIN_DESC* desc) {
    struct swapchain* sc = impl_from_swapchain(iface);
    memset(desc, 0, sizeof *desc);
    desc->BufferDesc.Width = sc->desc.Width;
    desc->BufferDesc.Height = sc->desc.Height;
    desc->BufferDesc.RefreshRate.Numerator = sc->refresh_millihz ? sc->refresh_millihz : 59940;
    desc->BufferDesc.RefreshRate.Denominator = 1000;
    desc->BufferDesc.Format = sc->desc.Format;
    desc->SampleDesc = sc->desc.SampleDesc;
    desc->BufferUsage = sc->desc.BufferUsage;
    desc->BufferCount = sc->desc.BufferCount;
    desc->Windowed = FALSE;
    desc->SwapEffect = sc->desc.SwapEffect;
    desc->Flags = sc->desc.Flags;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_ResizeBuffers(IDXGISwapChain3* iface, UINT count, UINT w, UINT h, DXGI_FORMAT f,
                                                  UINT flags) {
    struct swapchain* sc = impl_from_swapchain(iface);
    (void)count; (void)flags;
    // the screen never changes: only a call that keeps the buffers as they are succeeds
    if ((!w || w == sc->desc.Width) && (!h || h == sc->desc.Height) && (f == DXGI_FORMAT_UNKNOWN || f == sc->desc.Format))
        return S_OK;
    say("ResizeBuffers %ux%u: not supported (the back buffers stay %ux%u)", w, h, sc->desc.Width, sc->desc.Height);
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE sc_ResizeTarget(IDXGISwapChain3* iface, const DXGI_MODE_DESC* desc) {
    (void)iface; (void)desc;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_GetContainingOutput(IDXGISwapChain3* iface, IDXGIOutput** output) {
    (void)iface;
    *output = NULL;
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE sc_GetFrameStatistics(IDXGISwapChain3* iface, DXGI_FRAME_STATISTICS* stats) {
    (void)iface; (void)stats;
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE sc_GetLastPresentCount(IDXGISwapChain3* iface, UINT* count) {
    *count = (UINT)impl_from_swapchain(iface)->presents;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_GetDesc1(IDXGISwapChain3* iface, DXGI_SWAP_CHAIN_DESC1* desc) {
    *desc = impl_from_swapchain(iface)->desc;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_GetFullscreenDesc(IDXGISwapChain3* iface, DXGI_SWAP_CHAIN_FULLSCREEN_DESC* desc) {
    struct swapchain* sc = impl_from_swapchain(iface);
    memset(desc, 0, sizeof *desc);
    desc->RefreshRate.Numerator = sc->refresh_millihz ? sc->refresh_millihz : 59940;
    desc->RefreshRate.Denominator = 1000;
    desc->Windowed = FALSE;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_GetHwnd(IDXGISwapChain3* iface, HWND* hwnd) {
    (void)iface;
    *hwnd = NULL;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_GetCoreWindow(IDXGISwapChain3* iface, REFIID iid, void** object) {
    (void)iface; (void)iid;
    *object = NULL;
    return DXGI_ERROR_INVALID_CALL;
}
static HRESULT STDMETHODCALLTYPE sc_Present1(IDXGISwapChain3* iface, UINT sync_interval, UINT flags,
                                             const DXGI_PRESENT_PARAMETERS* parameters) {
    (void)parameters;
    return sc_Present(iface, sync_interval, flags);
}
static BOOL STDMETHODCALLTYPE sc_IsTemporaryMonoSupported(IDXGISwapChain3* iface) {
    (void)iface;
    return FALSE;
}
static HRESULT STDMETHODCALLTYPE sc_GetRestrictToOutput(IDXGISwapChain3* iface, IDXGIOutput** output) {
    (void)iface;
    *output = NULL;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_SetBackgroundColor(IDXGISwapChain3* iface, const DXGI_RGBA* color) {
    (void)iface; (void)color;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_GetBackgroundColor(IDXGISwapChain3* iface, DXGI_RGBA* color) {
    (void)iface;
    memset(color, 0, sizeof *color);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_SetRotation(IDXGISwapChain3* iface, DXGI_MODE_ROTATION rotation) {
    (void)iface;
    return rotation == DXGI_MODE_ROTATION_IDENTITY ? S_OK : DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE sc_GetRotation(IDXGISwapChain3* iface, DXGI_MODE_ROTATION* rotation) {
    (void)iface;
    *rotation = DXGI_MODE_ROTATION_IDENTITY;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_SetSourceSize(IDXGISwapChain3* iface, UINT width, UINT height) {
    (void)iface; (void)width; (void)height;
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE sc_GetSourceSize(IDXGISwapChain3* iface, UINT* width, UINT* height) {
    struct swapchain* sc = impl_from_swapchain(iface);
    *width = sc->desc.Width;
    *height = sc->desc.Height;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_SetMaximumFrameLatency(IDXGISwapChain3* iface, UINT latency) {
    (void)iface; (void)latency;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_GetMaximumFrameLatency(IDXGISwapChain3* iface, UINT* latency) {
    *latency = impl_from_swapchain(iface)->image_count;
    return S_OK;
}
static HANDLE STDMETHODCALLTYPE sc_GetFrameLatencyWaitableObject(IDXGISwapChain3* iface) {
    (void)iface;
    return NULL;
}
static HRESULT STDMETHODCALLTYPE sc_SetMatrixTransform(IDXGISwapChain3* iface, const DXGI_MATRIX_3X2_F* matrix) {
    (void)iface; (void)matrix;
    return DXGI_ERROR_INVALID_CALL;
}
static HRESULT STDMETHODCALLTYPE sc_GetMatrixTransform(IDXGISwapChain3* iface, DXGI_MATRIX_3X2_F* matrix) {
    (void)iface; (void)matrix;
    return DXGI_ERROR_INVALID_CALL;
}
static UINT STDMETHODCALLTYPE sc_GetCurrentBackBufferIndex(IDXGISwapChain3* iface) {
    return impl_from_swapchain(iface)->current;
}
static HRESULT STDMETHODCALLTYPE sc_CheckColorSpaceSupport(IDXGISwapChain3* iface, DXGI_COLOR_SPACE_TYPE type, UINT* support) {
    (void)iface;
    *support = type == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 ? DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT : 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_SetColorSpace1(IDXGISwapChain3* iface, DXGI_COLOR_SPACE_TYPE type) {
    (void)iface;
    return type == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 ? S_OK : DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE sc_ResizeBuffers1(IDXGISwapChain3* iface, UINT count, UINT w, UINT h, DXGI_FORMAT f,
                                                   UINT flags, const UINT* node_mask, IUnknown* const* present_queue) {
    (void)node_mask; (void)present_queue;
    return sc_ResizeBuffers(iface, count, w, h, f, flags);
}

static const IDXGISwapChain3Vtbl s_swapchain_vtbl = {
    .QueryInterface = sc_QueryInterface,
    .AddRef = sc_AddRef,
    .Release = sc_Release,
    .SetPrivateData = sc_SetPrivateData,
    .GetPrivateDataInterface = sc_GetPrivateDataInterface,
    .GetPrivateData = sc_GetPrivateData,
    .GetParent = sc_GetParent,
    .GetDevice = sc_GetDevice,
    .Present = sc_Present,
    .GetBuffer = sc_GetBuffer,
    .SetFullscreenState = sc_SetFullscreenState,
    .GetFullscreenState = sc_GetFullscreenState,
    .GetDesc = sc_GetDesc,
    .ResizeBuffers = sc_ResizeBuffers,
    .ResizeTarget = sc_ResizeTarget,
    .GetContainingOutput = sc_GetContainingOutput,
    .GetFrameStatistics = sc_GetFrameStatistics,
    .GetLastPresentCount = sc_GetLastPresentCount,
    .GetDesc1 = sc_GetDesc1,
    .GetFullscreenDesc = sc_GetFullscreenDesc,
    .GetHwnd = sc_GetHwnd,
    .GetCoreWindow = sc_GetCoreWindow,
    .Present1 = sc_Present1,
    .IsTemporaryMonoSupported = sc_IsTemporaryMonoSupported,
    .GetRestrictToOutput = sc_GetRestrictToOutput,
    .SetBackgroundColor = sc_SetBackgroundColor,
    .GetBackgroundColor = sc_GetBackgroundColor,
    .SetRotation = sc_SetRotation,
    .GetRotation = sc_GetRotation,
    .SetSourceSize = sc_SetSourceSize,
    .GetSourceSize = sc_GetSourceSize,
    .SetMaximumFrameLatency = sc_SetMaximumFrameLatency,
    .GetMaximumFrameLatency = sc_GetMaximumFrameLatency,
    .GetFrameLatencyWaitableObject = sc_GetFrameLatencyWaitableObject,
    .SetMatrixTransform = sc_SetMatrixTransform,
    .GetMatrixTransform = sc_GetMatrixTransform,
    .GetCurrentBackBufferIndex = sc_GetCurrentBackBufferIndex,
    .CheckColorSpaceSupport = sc_CheckColorSpaceSupport,
    .SetColorSpace1 = sc_SetColorSpace1,
    .ResizeBuffers1 = sc_ResizeBuffers1,
};

static int load_vk(struct swapchain* sc, VkInstance instance) {
    const PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)vk_icdGetInstanceProcAddr;
#define INSTANCE_FN(name) (sc->vk.name = (PFN_vk##name)gipa(instance, "vk" #name))
#define DEVICE_FN(name) (sc->vk.name = (PFN_vk##name)sc->vk.GetDeviceProcAddr(sc->vk_device, "vk" #name))
    if (!INSTANCE_FN(GetDeviceProcAddr) || !INSTANCE_FN(GetPhysicalDeviceMemoryProperties) ||
        !INSTANCE_FN(GetPhysicalDeviceDisplayPropertiesKHR) || !INSTANCE_FN(GetDisplayModePropertiesKHR) ||
        !INSTANCE_FN(CreateDisplayPlaneSurfaceKHR) || !INSTANCE_FN(GetPhysicalDeviceSurfaceSupportKHR) ||
        !INSTANCE_FN(GetPhysicalDeviceSurfaceCapabilitiesKHR) || !INSTANCE_FN(GetPhysicalDeviceSurfaceFormatsKHR) ||
        !INSTANCE_FN(DestroySurfaceKHR))
        return 0;
    INSTANCE_FN(GetPhysicalDeviceSurfacePresentModesKHR);   /* optional: PS5_PRESENT_MODE */
    INSTANCE_FN(GetPhysicalDeviceProperties);               /* optional: frame generation's GPU timing */
    DEVICE_FN(CreateQueryPool);
    DEVICE_FN(DestroyQueryPool);
    DEVICE_FN(CmdResetQueryPool);
    DEVICE_FN(CmdWriteTimestamp);
    DEVICE_FN(GetQueryPoolResults);
    return DEVICE_FN(CreateSwapchainKHR) && DEVICE_FN(DestroySwapchainKHR) && DEVICE_FN(GetSwapchainImagesKHR) &&
           DEVICE_FN(AcquireNextImageKHR) && DEVICE_FN(QueuePresentKHR) && DEVICE_FN(CreateImage) &&
           DEVICE_FN(DestroyImage) && DEVICE_FN(GetImageMemoryRequirements) && DEVICE_FN(AllocateMemory) &&
           DEVICE_FN(FreeMemory) && DEVICE_FN(BindImageMemory) && DEVICE_FN(CreateCommandPool) &&
           DEVICE_FN(DestroyCommandPool) && DEVICE_FN(AllocateCommandBuffers) && DEVICE_FN(FreeCommandBuffers) && DEVICE_FN(BeginCommandBuffer) &&
           DEVICE_FN(EndCommandBuffer) && DEVICE_FN(CmdPipelineBarrier) && DEVICE_FN(CmdBlitImage) &&
           DEVICE_FN(CmdCopyImage) && DEVICE_FN(CmdClearColorImage) && DEVICE_FN(QueueSubmit) &&
           DEVICE_FN(QueueWaitIdle) && DEVICE_FN(CreateFence) && DEVICE_FN(DestroyFence) && DEVICE_FN(WaitForFences) &&
           DEVICE_FN(ResetFences) && DEVICE_FN(CreateSemaphore) && DEVICE_FN(DestroySemaphore);
#undef INSTANCE_FN
#undef DEVICE_FN
}

// A back buffer: an image of ours, device-local, that vkd3d wraps as an ID3D12Resource.
static HRESULT create_buffer(struct swapchain* sc, VkPhysicalDevice physical, uint32_t i) {
    VkImageCreateInfo info;
    memset(&info, 0, sizeof info);
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;  // (views in another format of the same class, e.g. sRGB)
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = sc->format;
    info.extent.width = sc->desc.Width;
    info.extent.height = sc->desc.Height;
    info.extent.depth = 1;
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (sc->desc.BufferUsage & DXGI_USAGE_UNORDERED_ACCESS) info.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkResult vr = sc->vk.CreateImage(sc->vk_device, &info, NULL, &sc->buffers[i]);
    if (vr != VK_SUCCESS) return E_FAIL;
    VkMemoryRequirements req;
    sc->vk.GetImageMemoryRequirements(sc->vk_device, sc->buffers[i], &req);
    VkPhysicalDeviceMemoryProperties props;
    sc->vk.GetPhysicalDeviceMemoryProperties(physical, &props);
    uint32_t type = UINT32_MAX;
    for (uint32_t t = 0; t < props.memoryTypeCount && type == UINT32_MAX; t++)
        if ((req.memoryTypeBits & (1u << t)) && (props.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            type = t;
    for (uint32_t t = 0; t < props.memoryTypeCount && type == UINT32_MAX; t++)
        if (req.memoryTypeBits & (1u << t)) type = t;
    VkMemoryAllocateInfo alloc;
    memset(&alloc, 0, sizeof alloc);
    alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = type;
    if (type == UINT32_MAX || sc->vk.AllocateMemory(sc->vk_device, &alloc, NULL, &sc->memory[i]) != VK_SUCCESS ||
        sc->vk.BindImageMemory(sc->vk_device, sc->buffers[i], sc->memory[i], 0) != VK_SUCCESS)
        return E_OUTOFMEMORY;

    struct vkd3d_image_resource_create_info wrap;
    memset(&wrap, 0, sizeof wrap);
    wrap.type = VKD3D_STRUCTURE_TYPE_IMAGE_RESOURCE_CREATE_INFO;
    wrap.vk_image = sc->buffers[i];
    wrap.desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    wrap.desc.Width = sc->desc.Width;
    wrap.desc.Height = sc->desc.Height;
    wrap.desc.DepthOrArraySize = 1;
    wrap.desc.MipLevels = 1;
    wrap.desc.Format = sc->desc.Format;
    wrap.desc.SampleDesc.Count = 1;
    wrap.desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    wrap.desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    if (sc->desc.BufferUsage & DXGI_USAGE_UNORDERED_ACCESS) wrap.desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    // PRESENT = COPY_SOURCE: ready for the blit after the app's barrier into PRESENT
    wrap.flags = VKD3D_RESOURCE_INITIAL_STATE_TRANSITION | VKD3D_RESOURCE_PRESENT_STATE_TRANSITION;
    wrap.present_state = D3D12_RESOURCE_STATE_COPY_SOURCE;
    return vkd3d_create_image_resource(sc->device, &wrap, &sc->resources[i]);
}

// The display's surface: VK_KHR_display's plane on the TV's mode (the first one near 60 Hz, else the first).
// The display mode: the first 119.88 Hz one (the largest size comes first) where the WSI offers it -- it does when
// the title's param.json declares high-frame-rate output and the TV takes 120 Hz at the console's present output, and
// VideoOut then refreshes at 120 Hz whichever mode is picked, so the 120 Hz mode is the true one; otherwise the first
// one near 60 Hz, as before. PS5_REFRESH=60 picks the 60 Hz mode.
static uint32_t pick_display_mode(const VkDisplayModePropertiesKHR* modes, uint32_t count) {
    const char* e = getenv("PS5_REFRESH");
    const int want60 = e && atoi(e) > 0 && atoi(e) < 100;
    if (!want60)
        for (uint32_t i = 0; i < count; i++)
            if (modes[i].parameters.refreshRate >= 100000) return i;
    for (uint32_t i = 0; i < count; i++)
        if (modes[i].parameters.refreshRate >= 59000 && modes[i].parameters.refreshRate <= 61000) return i;
    return 0;
}

static HRESULT create_surface(struct swapchain* sc, VkInstance instance, VkPhysicalDevice physical) {
    VkDisplayPropertiesKHR display;
    uint32_t count = 1;
    VkResult vr = sc->vk.GetPhysicalDeviceDisplayPropertiesKHR(physical, &count, &display);
    if ((vr != VK_SUCCESS && vr != VK_INCOMPLETE) || !count) {
        say("CreateSwapChain: no display (%d, %u)", (int)vr, count);
        return E_FAIL;
    }
    VkDisplayModePropertiesKHR modes[16];
    count = 16;
    vr = sc->vk.GetDisplayModePropertiesKHR(physical, display.display, &count, modes);   // VK_INCOMPLETE: more there
    if ((vr != VK_SUCCESS && vr != VK_INCOMPLETE) || !count) {
        say("CreateSwapChain: the display has no modes (%d)", (int)vr);
        return E_FAIL;
    }
    const uint32_t pick = pick_display_mode(modes, count);
    for (uint32_t i = 0; i < count; i++) sc->output_120 |= modes[i].parameters.refreshRate >= 100000;
    sc->screen_w = modes[pick].parameters.visibleRegion.width;
    sc->screen_h = modes[pick].parameters.visibleRegion.height;
    sc->refresh_millihz = modes[pick].parameters.refreshRate;
    if (!sc->screen_w || !sc->screen_h) {
        sc->screen_w = display.physicalResolution.width;
        sc->screen_h = display.physicalResolution.height;
    }
    VkDisplaySurfaceCreateInfoKHR info;
    memset(&info, 0, sizeof info);
    info.sType = VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR;
    info.displayMode = modes[pick].displayMode;
    info.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    info.globalAlpha = 1.0f;
    info.alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    info.imageExtent.width = sc->screen_w;
    info.imageExtent.height = sc->screen_h;
    vr = sc->vk.CreateDisplayPlaneSurfaceKHR(instance, &info, NULL, &sc->surface);
    if (vr != VK_SUCCESS) {
        say("CreateSwapChain: vkCreateDisplayPlaneSurfaceKHR failed (%d)", (int)vr);
        return E_FAIL;
    }
    say("display: %s, mode %u of %u%s: %ux%u at %.3f Hz", display.displayName ? display.displayName : "?", pick, count,
        vr == VK_INCOMPLETE ? "+" : "", sc->screen_w, sc->screen_h, sc->refresh_millihz / 1000.0);
    return S_OK;
}

static HRESULT swapchain_init(struct swapchain* sc, IDXGIFactory4* factory, ID3D12CommandQueue* queue,
                              const DXGI_SWAP_CHAIN_DESC1* desc) {
    sc->iface.lpVtbl = &s_swapchain_vtbl;
    sc->refcount = 1;
    sc->factory = factory;
    factory->lpVtbl->AddRef(factory);
    sc->queue = queue;
    queue->lpVtbl->AddRef(queue);
    HRESULT hr = queue->lpVtbl->GetDevice(queue, &IID_ID3D12Device, (void**)&sc->device);
    if (FAILED(hr)) return hr;
    sc->desc = *desc;
    if (!sc->desc.Width) sc->desc.Width = 1280;
    if (!sc->desc.Height) sc->desc.Height = 720;
    sc->buffer_count = desc->BufferCount < 1 ? 1 : desc->BufferCount > MAX_BUFFERS ? MAX_BUFFERS : desc->BufferCount;
    switch (desc->Format) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: sc->format = VK_FORMAT_R8G8B8A8_UNORM; break;
    case DXGI_FORMAT_B8G8R8A8_UNORM: sc->format = VK_FORMAT_B8G8R8A8_UNORM; break;
    default:
        say("CreateSwapChain: back buffer format %u not supported (R8G8B8A8_UNORM, B8G8R8A8_UNORM)", (unsigned)desc->Format);
        return DXGI_ERROR_UNSUPPORTED;
    }
    sc->vk_device = vkd3d_get_vk_device(sc->device);
    const VkPhysicalDevice physical = vkd3d_get_vk_physical_device(sc->device);
    const VkInstance instance = vkd3d_instance_get_vk_instance(vkd3d_instance_from_device(sc->device));
    sc->physical = physical;
    sc->instance = instance;
    if (!load_vk(sc, instance)) {
        say("CreateSwapChain: Vulkan functions missing");
        return E_FAIL;
    }
    if (FAILED(hr = create_surface(sc, instance, physical))) return hr;
    VkBool32 supported = VK_FALSE;
    sc->vk.GetPhysicalDeviceSurfaceSupportKHR(physical, vkd3d_get_vk_queue_family_index(queue), sc->surface, &supported);
    VkSurfaceCapabilitiesKHR caps;
    memset(&caps, 0, sizeof caps);
    sc->vk.GetPhysicalDeviceSurfaceCapabilitiesKHR(physical, sc->surface, &caps);
    VkSurfaceFormatKHR formats[16];
    uint32_t format_count = 16;
    sc->vk.GetPhysicalDeviceSurfaceFormatsKHR(physical, sc->surface, &format_count, formats);
    sc->screen_format = VK_FORMAT_UNDEFINED;
    for (uint32_t i = 0; i < format_count; i++)   // the back buffers' format if the display takes it
        if (formats[i].format == sc->format) sc->screen_format = sc->format;
    for (uint32_t i = 0; i < format_count && sc->screen_format == VK_FORMAT_UNDEFINED; i++)
        if (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM || formats[i].format == VK_FORMAT_R8G8B8A8_UNORM)
            sc->screen_format = formats[i].format;
    if (sc->screen_format == VK_FORMAT_UNDEFINED && format_count) sc->screen_format = formats[0].format;
    if (caps.currentExtent.width && caps.currentExtent.width != UINT32_MAX) {
        sc->screen_w = caps.currentExtent.width;
        sc->screen_h = caps.currentExtent.height;
    }
    // FSR 3 frame generation: two display images a real frame (the generated one, the real one held for its time) and
    // the one on screen: five where the display refreshes at 120 Hz (or PS5_FSR3_FG=1 asks for it on a 60 Hz one).
    // At 120 Hz the game (60 at most) never fills them: no queue builds up.
    const int fg_images = sc->refresh_millihz >= 100000 || fg_env_long("PS5_FSR3_FG", 0) > 0;
    uint32_t want = fg_images ? 5 : 3;
    if (want < caps.minImageCount) want = caps.minImageCount;
    if (caps.maxImageCount && want > caps.maxImageCount) want = caps.maxImageCount;
    if (want > MAX_IMAGES) want = MAX_IMAGES;

    VkSwapchainCreateInfoKHR info;
    memset(&info, 0, sizeof info);
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = sc->surface;
    info.minImageCount = want;
    info.imageFormat = sc->screen_format;
    info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    info.imageExtent.width = sc->screen_w;
    info.imageExtent.height = sc->screen_h;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    /* PS5_PRESENT_MODE=immediate|mailbox|fifo_relaxed (default fifo): FIFO holds every frame to the next refresh, so at
     * 120 Hz a 20 ms frame is shown at 16.7 or 25 ms (48 fps). Used only when the display surface lists the mode. */
    {
        const char* pm = getenv("PS5_PRESENT_MODE");
        VkPresentModeKHR want_mode = VK_PRESENT_MODE_FIFO_KHR;
        if (pm && !strcmp(pm, "immediate")) want_mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
        else if (pm && !strcmp(pm, "mailbox")) want_mode = VK_PRESENT_MODE_MAILBOX_KHR;
        else if (pm && !strcmp(pm, "fifo_relaxed")) want_mode = VK_PRESENT_MODE_FIFO_RELAXED_KHR;
        if (want_mode != VK_PRESENT_MODE_FIFO_KHR) {
            VkPresentModeKHR modes[8];
            uint32_t mode_count = 0;
            if (sc->vk.GetPhysicalDeviceSurfacePresentModesKHR) {
                mode_count = 8;
                if (sc->vk.GetPhysicalDeviceSurfacePresentModesKHR(physical, sc->surface, &mode_count, modes) < 0)
                    mode_count = 0;
            }
            int have = 0;
            for (uint32_t i = 0; i < mode_count; i++) have |= modes[i] == want_mode;
            say("CreateSwapChain: PS5_PRESENT_MODE=%s: the surface lists %u modes (%d %d %d %d); %s", pm, mode_count,
                mode_count > 0 ? (int)modes[0] : -1, mode_count > 1 ? (int)modes[1] : -1,
                mode_count > 2 ? (int)modes[2] : -1, mode_count > 3 ? (int)modes[3] : -1,
                have ? "using it" : "not there, FIFO");
            if (have) info.presentMode = want_mode;
        }
    }
    info.clipped = VK_TRUE;
    VkResult vr = sc->vk.CreateSwapchainKHR(sc->vk_device, &info, NULL, &sc->vk_swapchain);
    if (vr != VK_SUCCESS) {
        say("CreateSwapChain: vkCreateSwapchainKHR failed (%d)", (int)vr);
        return E_FAIL;
    }
    sc->image_count = MAX_IMAGES;
    vr = sc->vk.GetSwapchainImagesKHR(sc->vk_device, sc->vk_swapchain, &sc->image_count, sc->images);
    if (vr != VK_SUCCESS && vr != VK_INCOMPLETE) return E_FAIL;

    for (uint32_t i = 0; i < sc->buffer_count; i++)
        if (FAILED(hr = create_buffer(sc, physical, i))) {
            say("CreateSwapChain: back buffer %u failed (hr %#x)", i, (unsigned)hr);
            return hr;
        }

    VkCommandPoolCreateInfo pool_info;
    memset(&pool_info, 0, sizeof pool_info);
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_info.queueFamilyIndex = vkd3d_get_vk_queue_family_index(queue);
    if (sc->vk.CreateCommandPool(sc->vk_device, &pool_info, NULL, &sc->pool) != VK_SUCCESS) return E_FAIL;
    VkCommandBufferAllocateInfo cmd_info;
    memset(&cmd_info, 0, sizeof cmd_info);
    cmd_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmd_info.commandPool = sc->pool;
    cmd_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmd_info.commandBufferCount = SLOTS;
    if (sc->vk.AllocateCommandBuffers(sc->vk_device, &cmd_info, sc->cmd) != VK_SUCCESS) return E_FAIL;
    VkFenceCreateInfo fence_info;
    memset(&fence_info, 0, sizeof fence_info);
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    VkSemaphoreCreateInfo semaphore_info;
    memset(&semaphore_info, 0, sizeof semaphore_info);
    semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (uint32_t i = 0; i < SLOTS; i++)
        if (sc->vk.CreateFence(sc->vk_device, &fence_info, NULL, &sc->fences[i]) != VK_SUCCESS ||
            sc->vk.CreateSemaphore(sc->vk_device, &semaphore_info, NULL, &sc->acquired[i]) != VK_SUCCESS)
            return E_FAIL;
    for (uint32_t i = 0; i < sc->image_count; i++)
        if (sc->vk.CreateSemaphore(sc->vk_device, &semaphore_info, NULL, &sc->presentable[i]) != VK_SUCCESS)
            return E_FAIL;
    // FSR 3 frame generation: the second image's acquire per slot, and the timestamps of its GPU work
    for (uint32_t i = 0; i < SLOTS; i++)
        if (sc->vk.CreateSemaphore(sc->vk_device, &semaphore_info, NULL, &sc->acquired2[i]) != VK_SUCCESS ||
            sc->vk.CreateSemaphore(sc->vk_device, &semaphore_info, NULL, &sc->acquired3[i]) != VK_SUCCESS)
            return E_FAIL;
    if (sc->vk.CreateQueryPool && sc->vk.GetPhysicalDeviceProperties && sc->vk.CmdWriteTimestamp &&
        sc->vk.CmdResetQueryPool && sc->vk.GetQueryPoolResults) {
        VkPhysicalDeviceProperties props;
        sc->vk.GetPhysicalDeviceProperties(physical, &props);
        VkQueryPoolCreateInfo qi;
        memset(&qi, 0, sizeof qi);
        qi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = 2 * SLOTS;
        sc->ts_period_ns = props.limits.timestampPeriod;
        if (props.limits.timestampPeriod <= 0.0f ||
            sc->vk.CreateQueryPool(sc->vk_device, &qi, NULL, &sc->queries) != VK_SUCCESS)
            sc->queries = VK_NULL_HANDLE;
    }

    // The back buffer's place on the screen: all of it, or the largest rectangle of the back buffer's shape
    uint32_t w = sc->screen_w, h = sc->screen_h;
    if ((uint64_t)sc->desc.Width * sc->screen_h > (uint64_t)sc->desc.Height * sc->screen_w)
        h = (uint32_t)((uint64_t)sc->screen_w * sc->desc.Height / sc->desc.Width);
    else if ((uint64_t)sc->desc.Width * sc->screen_h < (uint64_t)sc->desc.Height * sc->screen_w)
        w = (uint32_t)((uint64_t)sc->screen_h * sc->desc.Width / sc->desc.Height);
    sc->letterbox = w != sc->screen_w || h != sc->screen_h;
    sc->dst0.x = (int32_t)((sc->screen_w - w) / 2);
    sc->dst0.y = (int32_t)((sc->screen_h - h) / 2);
    sc->dst1.x = sc->dst0.x + (int32_t)w;
    sc->dst1.y = sc->dst0.y + (int32_t)h;
    sc->dst1.z = 1;

    pthread_mutex_lock(&s_stats_lock);
    memset(&s_stats, 0, sizeof s_stats);
    s_stats.back_width = sc->desc.Width;
    s_stats.back_height = sc->desc.Height;
    s_stats.screen_width = sc->screen_w;
    s_stats.screen_height = sc->screen_h;
    s_stats.refresh_millihz = sc->refresh_millihz;
    pthread_mutex_unlock(&s_stats_lock);
    say("swap chain: %u back buffers %ux%u (format %u) -> %u display images %ux%u (format %d, %s)%s", sc->buffer_count,
        sc->desc.Width, sc->desc.Height, (unsigned)sc->desc.Format, sc->image_count, sc->screen_w, sc->screen_h,
        (int)sc->screen_format, supported ? "queue can present" : "QUEUE CANNOT PRESENT",
        sc->letterbox ? " (letterboxed)" : "");
    // PS5_REFRESH=60 on a title that declares 120 Hz output: VideoOut stays at 120 Hz whichever mode was picked, so each
    // flip is shown for two refreshes at least (60 Hz pacing, as a 60 Hz title had)
    {
        const char* e = getenv("PS5_REFRESH");
        if (e && atoi(e) > 0 && atoi(e) < 100 && sc->output_120)
            say("PS5_REFRESH=%s: 60 Hz pacing (wsi_videoout_set_flip_rate(1) -> %d)", e, wsi_videoout_set_flip_rate(1));
    }
    pthread_mutex_lock(&s_fg.lock);
    s_fg.sc = sc;
    s_fg.pace = (int)fg_env_long("PS5_FSR3_FG_PACE", 1);
    s_fg.lead_us = fg_env_long("PS5_FSR3_FG_LEAD_US", 0);
    s_fg.show = (int)fg_env_long("PS5_FSR3_FG_SHOW", 0);
    s_fg.show_reset = (int)fg_env_long("PS5_FSR3_FG_SHOW_RESET", 0);
    s_fg.multi = (int)fg_env_long("PS5_FSR3_FG_MULTI", 0);
    {   // PS5_REFRESH=60 shows each flip two refreshes: thirds would be 20 real frames a second
        const long r = fg_env_long("PS5_REFRESH", 0);
        if (r > 0 && r < 100) s_fg.multi = 2;
    }
    pthread_mutex_unlock(&s_fg.lock);
    return S_OK;
}

// --- FSR 3 frame generation: the renderer's calls -------------------------------------------------------------
int ps5_d3d12_fg_status(unsigned* refresh_millihz, unsigned* images) {
    pthread_mutex_lock(&s_fg.lock);
    const struct swapchain* sc = s_fg.sc;
    const int ok = sc && sc->image_count >= 4;
    if (refresh_millihz) *refresh_millihz = sc ? sc->refresh_millihz : 0;
    if (images) *images = sc ? sc->image_count : 0;
    const int st = s_fg.init_state;
    pthread_mutex_unlock(&s_fg.lock);
    return !ok ? 0 : st == 2 ? 2 : st < 0 ? -1 : 1;
}

int ps5_d3d12_fg_prepare(unsigned w, unsigned h) {
    pthread_mutex_lock(&s_fg.lock);
    int r = 0;
    if (s_fg.sc && s_fg.sc->image_count >= 4) {
        if (s_fg.init_state == 0) {
            s_fg.init_w = w;
            s_fg.init_h = h;
            s_fg.init_state = 1;
        }
        if (!s_fg.thread_on) {
            pthread_t t;
            if (pthread_create(&t, NULL, fg_thread, NULL) == 0) {
                s_fg.thread_on = 1;
                pthread_detach(t);
            } else {
                say("fg: the pacing thread was not started: frame generation off");
                s_fg.init_state = -1;
            }
        }
        pthread_cond_signal(&s_fg.cond);
        r = s_fg.init_state < 0 ? -1 : (s_fg.init_w == w && s_fg.init_h == h) ? 1 : 0;
    }
    pthread_mutex_unlock(&s_fg.lock);
    return r;
}

void ps5_d3d12_fg_next(const ps5_d3d12_fg_inputs_t* in) {
    pthread_mutex_lock(&s_fg.lock);
    if (in && in->size == sizeof *in) {
        s_fg.next = *in;
        s_fg.next_valid = 1;
    } else {
        s_fg.next_valid = 0;
    }
    pthread_mutex_unlock(&s_fg.lock);
}

// A texture for the renderer's depth or motion (R32_FLOAT, R16G16_FLOAT; UAV and SRV), whose Vulkan image frame
// generation reads: our image, cleared to 0, in SHADER_READ_ONLY_OPTIMAL (the D3D12 state NON_PIXEL_SHADER_RESOURCE it
// is made in), wrapped by vkd3d. Needs the swap chain (its queue).
HRESULT ps5_d3d12_fg_texture(ID3D12Device* device, unsigned w, unsigned h, DXGI_FORMAT format, ID3D12Resource** out) {
    *out = NULL;
    pthread_mutex_lock(&s_fg.lock);
    struct swapchain* sc = s_fg.sc;
    int slot = -1;
    for (int i = 0; i < FG_TEXTURES && slot < 0; i++)
        if (!s_fg.tex[i].res) slot = i;
    pthread_mutex_unlock(&s_fg.lock);
    if (!sc || slot < 0) return E_FAIL;
    const VkFormat vf = vkd3d_get_vk_format(format);
    if (vf == VK_FORMAT_UNDEFINED) return E_INVALIDARG;
    VkImageCreateInfo info;
    memset(&info, 0, sizeof info);
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = vf;
    info.extent.width = w;
    info.extent.height = h;
    info.extent.depth = 1;
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    if (sc->vk.CreateImage(sc->vk_device, &info, NULL, &image) != VK_SUCCESS) return E_FAIL;
    VkMemoryRequirements req;
    sc->vk.GetImageMemoryRequirements(sc->vk_device, image, &req);
    VkPhysicalDeviceMemoryProperties props;
    sc->vk.GetPhysicalDeviceMemoryProperties(sc->physical, &props);
    uint32_t type = UINT32_MAX;
    for (uint32_t t = 0; t < props.memoryTypeCount && type == UINT32_MAX; t++)
        if ((req.memoryTypeBits & (1u << t)) && (props.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            type = t;
    VkMemoryAllocateInfo alloc;
    memset(&alloc, 0, sizeof alloc);
    alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = type;
    if (type == UINT32_MAX || sc->vk.AllocateMemory(sc->vk_device, &alloc, NULL, &mem) != VK_SUCCESS ||
        sc->vk.BindImageMemory(sc->vk_device, image, mem, 0) != VK_SUCCESS) {
        if (mem) sc->vk.FreeMemory(sc->vk_device, mem, NULL);
        sc->vk.DestroyImage(sc->vk_device, image, NULL);
        return E_OUTOFMEMORY;
    }
    // cleared (0: near... nothing moved) and in SHADER_READ_ONLY_OPTIMAL, once, on the queue
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ci.commandPool = sc->pool;
    ci.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ci.commandBufferCount = 1;
    VkFence fence = VK_NULL_HANDLE;
    VkFenceCreateInfo fi;
    memset(&fi, 0, sizeof fi);
    fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    pthread_mutex_lock(&s_fg.lock);   // (the pool is the Presents' too)
    int ok = sc->vk.AllocateCommandBuffers(sc->vk_device, &ci, &cmd) == VK_SUCCESS &&
             sc->vk.CreateFence(sc->vk_device, &fi, NULL, &fence) == VK_SUCCESS;
    if (ok) {
        VkCommandBufferBeginInfo begin;
        memset(&begin, 0, sizeof begin);
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        sc->vk.BeginCommandBuffer(cmd, &begin);
        VkImageMemoryBarrier b;
        memset(&b, 0, sizeof b);
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.layerCount = 1;
        sc->vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL,
                                  1, &b);
        const VkClearColorValue zero = {{0.0f, 0.0f, 0.0f, 0.0f}};
        sc->vk.CmdClearColorImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &b.subresourceRange);
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        sc->vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0,
                                  NULL, 1, &b);
        sc->vk.EndCommandBuffer(cmd);
        VkSubmitInfo submit;
        memset(&submit, 0, sizeof submit);
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        const VkQueue queue = vkd3d_acquire_vk_queue(sc->queue);
        ok = sc->vk.QueueSubmit(queue, 1, &submit, fence) == VK_SUCCESS;
        vkd3d_release_vk_queue(sc->queue);
        if (ok) sc->vk.WaitForFences(sc->vk_device, 1, &fence, VK_TRUE, UINT64_MAX);
    }
    if (fence) sc->vk.DestroyFence(sc->vk_device, fence, NULL);
    if (cmd) sc->vk.FreeCommandBuffers(sc->vk_device, sc->pool, 1, &cmd);
    pthread_mutex_unlock(&s_fg.lock);
    if (!ok) {
        sc->vk.FreeMemory(sc->vk_device, mem, NULL);
        sc->vk.DestroyImage(sc->vk_device, image, NULL);
        return E_FAIL;
    }
    struct vkd3d_image_resource_create_info wrap;
    memset(&wrap, 0, sizeof wrap);
    wrap.type = VKD3D_STRUCTURE_TYPE_IMAGE_RESOURCE_CREATE_INFO;
    wrap.vk_image = image;
    wrap.desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    wrap.desc.Width = w;
    wrap.desc.Height = h;
    wrap.desc.DepthOrArraySize = 1;
    wrap.desc.MipLevels = 1;
    wrap.desc.Format = format;
    wrap.desc.SampleDesc.Count = 1;
    wrap.desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    wrap.desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    wrap.flags = 0;   // no first-use transition: the image is already in its NON_PIXEL_SHADER_RESOURCE layout
    ID3D12Resource* res = NULL;
    const HRESULT hr = vkd3d_create_image_resource(device, &wrap, &res);
    if (FAILED(hr)) {
        sc->vk.FreeMemory(sc->vk_device, mem, NULL);
        sc->vk.DestroyImage(sc->vk_device, image, NULL);
        return hr;
    }
    pthread_mutex_lock(&s_fg.lock);
    s_fg.tex[slot].res = res;
    s_fg.tex[slot].image = image;
    s_fg.tex[slot].mem = mem;
    s_fg.tex[slot].w = w;
    s_fg.tex[slot].h = h;
    pthread_mutex_unlock(&s_fg.lock);
    say("fg: texture %ux%u format %u for the renderer (our image, wrapped by vkd3d)", w, h, (unsigned)format);
    *out = res;
    return S_OK;
}

// --- v00.92: FSR 3 anti-aliasing (ps5_fg.cpp ps5_aa_*) ------------------------------------------------------------
// The renderer's SetMarker(PS5_D3D12_AA_MARKER) reaches aa_marker through vkd3d (vkd3d_gowa_set_external_record),
// on the thread recording that command list, outside a render pass: AMD's passes are recorded into the list's own
// command buffer there, in the frame's order. The images are ours (ps5_d3d12_fg_texture), so their Vulkan layouts
// are the ones their D3D12 states give: SHADER_READ_ONLY_OPTIMAL for the inputs, GENERAL for the output (UAV).
static struct {
    int state;                    // 0 not made, 1 ready, -1 failed
    unsigned w, h;
    unsigned long long calls, bad;
    volatile unsigned long long failed;   // frames whose output is the plain scene (ps5_d3d12_aa_failures)
} s_aa;

unsigned long long ps5_d3d12_aa_failures(void) { return __atomic_load_n(&s_aa.failed, __ATOMIC_RELAXED); }

// AMD's pass not recorded: the output is the scene as it is (the renderer shows it either way; the marker is
// recorded asynchronously, so nothing tells it in time). color: SHADER_READ_ONLY_OPTIMAL, output: GENERAL; both
// back after.
static void aa_fallback_copy(struct swapchain* sc, VkCommandBuffer cmd, VkImage color, VkImage output, unsigned w,
                             unsigned h) {
    VkImageMemoryBarrier b[2];
    memset(b, 0, sizeof b);
    for (int i = 0; i < 2; i++) {
        b[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b[i].srcQueueFamilyIndex = b[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b[i].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b[i].subresourceRange.levelCount = 1;
        b[i].subresourceRange.layerCount = 1;
    }
    b[0].image = color;
    b[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    b[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b[0].oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b[1].image = output;
    b[1].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    b[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b[1].oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    b[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    sc->vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 2, b);
    VkImageCopy copy;
    memset(&copy, 0, sizeof copy);
    copy.srcSubresource.aspectMask = copy.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.srcSubresource.layerCount = copy.dstSubresource.layerCount = 1;
    copy.extent.width = w;
    copy.extent.height = h;
    copy.extent.depth = 1;
    sc->vk.CmdCopyImage(cmd, color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, output, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    b[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b[0].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    b[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b[0].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    b[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b[1].newLayout = VK_IMAGE_LAYOUT_GENERAL;
    sc->vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 2, b);
}

static void aa_marker(VkCommandBuffer cmd, const void* data, unsigned size) {
    const ps5_d3d12_aa_inputs_t* in = (const ps5_d3d12_aa_inputs_t*)data;
    if (!in || size != sizeof *in || in->size != sizeof *in) {
        if (s_aa.bad++ < 4) say("aa: a marker with %u bytes of inputs (%u expected): ignored", size, (unsigned)sizeof *in);
        return;
    }
    if (in->result) *in->result = 0;
    unsigned w[4] = {0, 0, 0, 0}, h[4] = {0, 0, 0, 0};
    pthread_mutex_lock(&s_fg.lock);
    struct swapchain* sc = s_fg.sc;
    const VkImage color = fg_tex_image(in->color, &w[0], &h[0]);
    const VkImage depth = fg_tex_image(in->depth, &w[1], &h[1]);
    const VkImage motion = fg_tex_image(in->motion, &w[2], &h[2]);
    const VkImage output = fg_tex_image(in->output, &w[3], &h[3]);
    pthread_mutex_unlock(&s_fg.lock);
    int sizes_ok = 1;
    for (int i = 0; i < 4; i++) sizes_ok &= w[i] == in->width && h[i] == in->height;
    if (!color || !depth || !motion || !output || !sizes_ok) {
        if (s_aa.bad++ < 4)
            say("aa: inputs not ours or not %ux%u (colour %ux%u, depth %ux%u, motion %ux%u, output %ux%u): not anti-aliased",
                in->width, in->height, w[0], h[0], w[1], h[1], w[2], h[2], w[3], h[3]);
        __atomic_add_fetch(&s_aa.failed, 1, __ATOMIC_RELAXED);
        if (sc && color && output && w[0] == w[3] && h[0] == h[3]) aa_fallback_copy(sc, cmd, color, output, w[0], h[0]);
        return;
    }
    ps5_aa_frame f;
    memset(&f, 0, sizeof f);
    f.color = color;
    f.depth = depth;
    f.motion = motion;
    f.output = output;
    f.width = in->width;
    f.height = in->height;
    f.jitter_x = in->jitter_x;
    f.jitter_y = in->jitter_y;
    f.dt_ms = in->dt_ms;
    f.cam_near = in->cam_near;
    f.cam_far = in->cam_far;
    f.fovy = in->fovy;
    f.sharpness = in->sharpness;
    f.reset = in->reset;
    f.flags = in->flags;
    const int ok = s_aa.state == 1 && ps5_aa_record(cmd, &f);
    if (in->result) *in->result = ok;
    if (!ok) {
        __atomic_add_fetch(&s_aa.failed, 1, __ATOMIC_RELAXED);
        if (sc) aa_fallback_copy(sc, cmd, color, output, in->width, in->height);
    }
    s_aa.calls++;
}

int ps5_d3d12_aa_prepare(unsigned w, unsigned h) {
    if (s_aa.state == 1 && s_aa.w == w && s_aa.h == h) return 1;
    if (s_aa.state < 0) return -1;
    pthread_mutex_lock(&s_fg.lock);
    struct swapchain* sc = s_fg.sc;
    pthread_mutex_unlock(&s_fg.lock);
    if (!sc) return 0;
    const unsigned long long t0 = present_now_us();
    const int ok = ps5_aa_init(sc->instance, sc->physical, sc->vk_device, (PFN_vkGetInstanceProcAddr)vk_icdGetInstanceProcAddr,
                               w, h, fg_log);
    say("aa: FSR 3 anti-aliasing contexts %s in %.0f ms (%ux%u)", ok ? "made" : "NOT made: anti-aliasing off",
        (present_now_us() - t0) / 1000.0, w, h);
    if (!ok) {
        s_aa.state = -1;
        return -1;
    }
    s_aa.w = w;
    s_aa.h = h;
    s_aa.state = 1;
    vkd3d_gowa_set_external_record(aa_marker);
    return 1;
}

// The display mode the swap chain will take (pick_display_mode), before it is made: for a renderer that sizes its
// output for the screen (FSR 1's upscaling). 1 when known.
int ps5_d3d12_display_mode(ID3D12Device* device, unsigned* w, unsigned* h, unsigned* refresh_millihz) {
    const PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)vk_icdGetInstanceProcAddr;
    const VkInstance instance = vkd3d_instance_get_vk_instance(vkd3d_instance_from_device(device));
    const VkPhysicalDevice physical = vkd3d_get_vk_physical_device(device);
    const PFN_vkGetPhysicalDeviceDisplayPropertiesKHR get_displays =
        (PFN_vkGetPhysicalDeviceDisplayPropertiesKHR)gipa(instance, "vkGetPhysicalDeviceDisplayPropertiesKHR");
    const PFN_vkGetDisplayModePropertiesKHR get_modes =
        (PFN_vkGetDisplayModePropertiesKHR)gipa(instance, "vkGetDisplayModePropertiesKHR");
    if (!get_displays || !get_modes) return 0;
    VkDisplayPropertiesKHR display;
    uint32_t count = 1;
    VkResult vr = get_displays(physical, &count, &display);
    if ((vr != VK_SUCCESS && vr != VK_INCOMPLETE) || !count) return 0;
    VkDisplayModePropertiesKHR modes[16];
    count = 16;
    vr = get_modes(physical, display.display, &count, modes);
    if ((vr != VK_SUCCESS && vr != VK_INCOMPLETE) || !count) return 0;
    const uint32_t pick = pick_display_mode(modes, count);
    *w = modes[pick].parameters.visibleRegion.width;
    *h = modes[pick].parameters.visibleRegion.height;
    if (refresh_millihz) *refresh_millihz = modes[pick].parameters.refreshRate;
    return *w && *h;
}

// --- The factory ----------------------------------------------------------------------------------------

struct factory {
    IDXGIFactory4 iface;
    LONG refcount;
};

static struct factory* impl_from_factory(IDXGIFactory4* iface) { return CONTAINING_RECORD(iface, struct factory, iface); }

static HRESULT STDMETHODCALLTYPE f_QueryInterface(IDXGIFactory4* iface, REFIID iid, void** out) {
    if (IsEqualGUID(iid, &IID_IUnknown) || IsEqualGUID(iid, &IID_IDXGIObject) || IsEqualGUID(iid, &IID_IDXGIFactory) ||
        IsEqualGUID(iid, &IID_IDXGIFactory1) || IsEqualGUID(iid, &IID_IDXGIFactory2) ||
        IsEqualGUID(iid, &IID_IDXGIFactory3) || IsEqualGUID(iid, &IID_IDXGIFactory4)) {
        iface->lpVtbl->AddRef(iface);
        *out = iface;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;  // IDXGIFactory5/6 among others: the callers fall back
}
static ULONG STDMETHODCALLTYPE f_AddRef(IDXGIFactory4* iface) {
    return (ULONG)__atomic_add_fetch(&impl_from_factory(iface)->refcount, 1, __ATOMIC_ACQ_REL);
}
static ULONG STDMETHODCALLTYPE f_Release(IDXGIFactory4* iface) {
    struct factory* f = impl_from_factory(iface);
    const LONG n = __atomic_sub_fetch(&f->refcount, 1, __ATOMIC_ACQ_REL);
    if (!n) free(f);
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE f_SetPrivateData(IDXGIFactory4* iface, REFGUID name, UINT size, const void* data) {
    (void)iface; (void)name; (void)size; (void)data;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE f_GetPrivateDataInterface(IDXGIFactory4* iface, REFGUID name, const IUnknown* unknown) {
    (void)iface; (void)name; (void)unknown;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE f_GetPrivateData(IDXGIFactory4* iface, REFGUID name, UINT* size, void* data) {
    (void)iface; (void)name; (void)data;
    if (size) *size = 0;
    return DXGI_ERROR_NOT_FOUND;
}
static HRESULT STDMETHODCALLTYPE f_GetParent(IDXGIFactory4* iface, REFIID iid, void** parent) {
    (void)iface; (void)iid;
    *parent = NULL;
    return E_NOINTERFACE;
}
static HRESULT STDMETHODCALLTYPE f_EnumAdapters(IDXGIFactory4* iface, UINT index, IDXGIAdapter** adapter) {
    (void)iface; (void)index;
    *adapter = NULL;
    return DXGI_ERROR_NOT_FOUND;  // no adapter objects: D3D12CreateDevice takes NULL
}
static HRESULT STDMETHODCALLTYPE f_MakeWindowAssociation(IDXGIFactory4* iface, HWND hwnd, UINT flags) {
    (void)iface; (void)hwnd; (void)flags;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE f_GetWindowAssociation(IDXGIFactory4* iface, HWND* hwnd) {
    (void)iface;
    *hwnd = NULL;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE f_CreateSwapChainForHwnd(IDXGIFactory4* iface, IUnknown* device, HWND window,
                                                          const DXGI_SWAP_CHAIN_DESC1* desc,
                                                          const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen,
                                                          IDXGIOutput* output, IDXGISwapChain1** out) {
    (void)window; (void)fullscreen; (void)output;
    *out = NULL;
    ID3D12CommandQueue* queue = NULL;
    if (!device || FAILED(device->lpVtbl->QueryInterface(device, &IID_ID3D12CommandQueue, (void**)&queue))) {
        say("CreateSwapChain: the device must be a D3D12 command queue");
        return DXGI_ERROR_INVALID_CALL;
    }
    struct swapchain* sc = calloc(1, sizeof *sc);
    if (!sc) {
        queue->lpVtbl->Release(queue);
        return E_OUTOFMEMORY;
    }
    const HRESULT hr = swapchain_init(sc, iface, queue, desc);
    queue->lpVtbl->Release(queue);
    if (FAILED(hr)) {
        swapchain_destroy(sc);
        return hr;
    }
    *out = (IDXGISwapChain1*)&sc->iface;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE f_CreateSwapChain(IDXGIFactory4* iface, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc,
                                                   IDXGISwapChain** out) {
    DXGI_SWAP_CHAIN_DESC1 d1;
    memset(&d1, 0, sizeof d1);
    d1.Width = desc->BufferDesc.Width;
    d1.Height = desc->BufferDesc.Height;
    d1.Format = desc->BufferDesc.Format;
    d1.SampleDesc = desc->SampleDesc;
    d1.BufferUsage = desc->BufferUsage;
    d1.BufferCount = desc->BufferCount;
    d1.SwapEffect = desc->SwapEffect;
    d1.Flags = desc->Flags;
    return f_CreateSwapChainForHwnd(iface, device, desc->OutputWindow, &d1, NULL, NULL, (IDXGISwapChain1**)out);
}
static HRESULT STDMETHODCALLTYPE f_CreateSoftwareAdapter(IDXGIFactory4* iface, HMODULE module, IDXGIAdapter** adapter) {
    (void)iface; (void)module;
    *adapter = NULL;
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE f_EnumAdapters1(IDXGIFactory4* iface, UINT index, IDXGIAdapter1** adapter) {
    (void)iface; (void)index;
    *adapter = NULL;
    return DXGI_ERROR_NOT_FOUND;
}
static BOOL STDMETHODCALLTYPE f_IsCurrent(IDXGIFactory4* iface) {
    (void)iface;
    return TRUE;
}
static BOOL STDMETHODCALLTYPE f_IsWindowedStereoEnabled(IDXGIFactory4* iface) {
    (void)iface;
    return FALSE;
}
static HRESULT STDMETHODCALLTYPE f_CreateSwapChainForCoreWindow(IDXGIFactory4* iface, IUnknown* device, IUnknown* window,
                                                                const DXGI_SWAP_CHAIN_DESC1* desc, IDXGIOutput* output,
                                                                IDXGISwapChain1** out) {
    (void)window;
    return f_CreateSwapChainForHwnd(iface, device, NULL, desc, NULL, output, out);
}
static HRESULT STDMETHODCALLTYPE f_GetSharedResourceAdapterLuid(IDXGIFactory4* iface, HANDLE resource, LUID* luid) {
    (void)iface; (void)resource; (void)luid;
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE f_RegisterStereoStatusWindow(IDXGIFactory4* iface, HWND window, UINT msg, DWORD* cookie) {
    (void)iface; (void)window; (void)msg; (void)cookie;
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE f_RegisterStereoStatusEvent(IDXGIFactory4* iface, HANDLE event, DWORD* cookie) {
    (void)iface; (void)event; (void)cookie;
    return DXGI_ERROR_UNSUPPORTED;
}
static void STDMETHODCALLTYPE f_UnregisterStereoStatus(IDXGIFactory4* iface, DWORD cookie) { (void)iface; (void)cookie; }
static HRESULT STDMETHODCALLTYPE f_RegisterOcclusionStatusWindow(IDXGIFactory4* iface, HWND window, UINT msg,
                                                                 DWORD* cookie) {
    (void)iface; (void)window; (void)msg; (void)cookie;
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE f_RegisterOcclusionStatusEvent(IDXGIFactory4* iface, HANDLE event, DWORD* cookie) {
    (void)iface; (void)event; (void)cookie;
    return DXGI_ERROR_UNSUPPORTED;
}
static void STDMETHODCALLTYPE f_UnregisterOcclusionStatus(IDXGIFactory4* iface, DWORD cookie) { (void)iface; (void)cookie; }
static HRESULT STDMETHODCALLTYPE f_CreateSwapChainForComposition(IDXGIFactory4* iface, IUnknown* device,
                                                                 const DXGI_SWAP_CHAIN_DESC1* desc, IDXGIOutput* output,
                                                                 IDXGISwapChain1** out) {
    return f_CreateSwapChainForHwnd(iface, device, NULL, desc, NULL, output, out);
}
static UINT STDMETHODCALLTYPE f_GetCreationFlags(IDXGIFactory4* iface) {
    (void)iface;
    return 0;
}
static HRESULT STDMETHODCALLTYPE f_EnumAdapterByLuid(IDXGIFactory4* iface, LUID luid, REFIID iid, void** adapter) {
    (void)iface; (void)luid; (void)iid;
    *adapter = NULL;
    return DXGI_ERROR_NOT_FOUND;
}
static HRESULT STDMETHODCALLTYPE f_EnumWarpAdapter(IDXGIFactory4* iface, REFIID iid, void** adapter) {
    (void)iface; (void)iid;
    *adapter = NULL;
    return DXGI_ERROR_UNSUPPORTED;
}

static const IDXGIFactory4Vtbl s_factory_vtbl = {
    .QueryInterface = f_QueryInterface,
    .AddRef = f_AddRef,
    .Release = f_Release,
    .SetPrivateData = f_SetPrivateData,
    .GetPrivateDataInterface = f_GetPrivateDataInterface,
    .GetPrivateData = f_GetPrivateData,
    .GetParent = f_GetParent,
    .EnumAdapters = f_EnumAdapters,
    .MakeWindowAssociation = f_MakeWindowAssociation,
    .GetWindowAssociation = f_GetWindowAssociation,
    .CreateSwapChain = f_CreateSwapChain,
    .CreateSoftwareAdapter = f_CreateSoftwareAdapter,
    .EnumAdapters1 = f_EnumAdapters1,
    .IsCurrent = f_IsCurrent,
    .IsWindowedStereoEnabled = f_IsWindowedStereoEnabled,
    .CreateSwapChainForHwnd = f_CreateSwapChainForHwnd,
    .CreateSwapChainForCoreWindow = f_CreateSwapChainForCoreWindow,
    .GetSharedResourceAdapterLuid = f_GetSharedResourceAdapterLuid,
    .RegisterStereoStatusWindow = f_RegisterStereoStatusWindow,
    .RegisterStereoStatusEvent = f_RegisterStereoStatusEvent,
    .UnregisterStereoStatus = f_UnregisterStereoStatus,
    .RegisterOcclusionStatusWindow = f_RegisterOcclusionStatusWindow,
    .RegisterOcclusionStatusEvent = f_RegisterOcclusionStatusEvent,
    .UnregisterOcclusionStatus = f_UnregisterOcclusionStatus,
    .CreateSwapChainForComposition = f_CreateSwapChainForComposition,
    .GetCreationFlags = f_GetCreationFlags,
    .EnumAdapterByLuid = f_EnumAdapterByLuid,
    .EnumWarpAdapter = f_EnumWarpAdapter,
};

static HRESULT create_factory(REFIID iid, void** out) {
    struct factory* f = calloc(1, sizeof *f);
    if (!f) return E_OUTOFMEMORY;
    f->iface.lpVtbl = &s_factory_vtbl;
    f->refcount = 1;
    const HRESULT hr = f->iface.lpVtbl->QueryInterface(&f->iface, iid, out);
    f->iface.lpVtbl->Release(&f->iface);
    return hr;
}

HRESULT __stdcall CreateDXGIFactory(REFIID iid, void** factory) { return create_factory(iid, factory); }
HRESULT __stdcall CreateDXGIFactory1(REFIID iid, void** factory) { return create_factory(iid, factory); }
HRESULT __stdcall CreateDXGIFactory2(UINT flags, REFIID iid, void** factory) {
    (void)flags;
    return create_factory(iid, factory);
}

// --- ps4-kit's names (gpu/ps4_d3d12.h) ---------------------------------------------------------------
// Code written for the PS4's layer (ps3kit's renderer, the game's shell) calls these; they are the calls above.
// ps4_d3d12_present_stats_t is ps5_d3d12_present_stats_t without the refresh rate at its end.
typedef int (*ps4_d3d12_signal_event_fn)(void* event);
void ps4_d3d12_set_event_signaler(ps4_d3d12_signal_event_fn fn) { ps5_d3d12_set_event_signaler(fn); }
typedef struct {
    unsigned long long presents, dropped;
    unsigned back_width, back_height;
    unsigned screen_width, screen_height;
} ps4_d3d12_present_stats_t;
void ps4_d3d12_present_stats(ps4_d3d12_present_stats_t* out) {
    ps5_d3d12_present_stats_t s;
    ps5_d3d12_present_stats(&s);
    out->presents = s.presents;
    out->dropped = s.dropped;
    out->back_width = s.back_width;
    out->back_height = s.back_height;
    out->screen_width = s.screen_width;
    out->screen_height = s.screen_height;
}
