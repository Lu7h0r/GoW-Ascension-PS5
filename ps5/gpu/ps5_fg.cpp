// AMD FSR 3 frame interpolation on the PS5 (see ps5_fg.h). Our glue, written for this title; the effects are AMD
// FidelityFX SDK 2.4.0's own frame interpolation and optical flow and its Vulkan backend, compiled unmodified from the
// game's tree (ps3kit/libs/video/third_party/ffx, MIT; licenses/FidelityFX-MIT.md), their shaders compiled to SPIR-V
// by that folder's ps5/gen_ffx_spirv.py. The sequence per frame follows the SDK's own frame-generation provider
// (framegeneration/fsr3/internal/ffx_provider_fsr3framegeneration.cpp): prepare (dilated depth and motion), optical
// flow on the presented colour, then interpolation into our output image.
//
// What the PS5 lacks for the backend, and this file supplies:
//   - the Vulkan loader's global functions (ffx_ps5_shim.h renames the backend's calls to ffxps5_vk*): RADV's
//     instance and device entry points instead;
//   - a sane descriptor pool: the backend sizes its one pool for the worst case of every effect at once (8.2 million
//     descriptors of each type for two contexts, ~1 GB of descriptor memory under RADV); frame interpolation and
//     optical flow need a few thousand, so vkCreateDescriptorPool is clamped (PS5_FG_POOL_DESCRIPTORS, default 16384);
//   - its memory accounting: every vkAllocateMemory of the backend is counted (ps5_fg_memory).
// And what the PS5 needs of the result: the generated frame made opaque (FSR leaves its alpha 0 on RDNA, which the
// PS5's video out shows black; see record_alpha) and the binding names the PS5's libc++ cuts to one letter repaired
// (see fix_names_CreatePipeline). Diagnostics, off unless asked: a self-test that reads every stage back
// (PS5_FSR3_FG_SELFTEST) and captures written as PPM files (PS5_FSR3_FG_SHOT); A/B switches PS5_FSR3_FG_FP16,
// PS5_FSR3_FG_WAVE, PS5_FSR3_FG_NAMEFIX, PS5_FSR3_FG_ALPHA.
#include "ps5_fg.h"

#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cmath>
#include <codecvt>
#include <locale>
#include <string>

#pragma clang diagnostic push   // AMD's headers: their warnings are not ours to fix
#pragma clang diagnostic ignored "-Wunknown-pragmas"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wmissing-braces"
#include "backend/vk/ffx_vk.h"
#include "framegeneration/fsr3/include/ffx_frameinterpolation.h"
#include "framegeneration/fsr3/include/ffx_opticalflow.h"
#include "upscalers/fsr3/include/ffx_fsr3upscaler.h"   // v00.92: anti-aliasing (ps5_aa_*)
#pragma clang diagnostic pop

extern "C" void ps4_kit_name_thread(const char* name) __attribute__((weak));   // ps4-kit (absent: threads unnamed)

namespace {

void (*g_log)(const char* line);

void say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void say(const char* fmt, ...) {
    char line[320];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (g_log) g_log(line);
    else fprintf(stderr, "[fg] %s\n", line);
}

VkInstance g_instance;
PFN_vkGetInstanceProcAddr g_gipa;
PFN_vkGetDeviceProcAddr g_gdpa;
VkDevice g_device;
PFN_vkCreateDescriptorPool g_create_pool;
PFN_vkAllocateMemory g_alloc;
PFN_vkFreeMemory g_free;
unsigned long long g_mem_bytes;

// the backend's allocations, by handle (a few dozen)
struct Alloc { VkDeviceMemory mem; VkDeviceSize size; };
Alloc g_allocs[512];
unsigned g_n_allocs;
pthread_mutex_t g_mem_mu = PTHREAD_MUTEX_INITIALIZER;   // v00.92: two effects' contexts, made on two threads

VKAPI_ATTR VkResult VKAPI_CALL clamp_CreateDescriptorPool(VkDevice d, const VkDescriptorPoolCreateInfo* ci,
                                                          const VkAllocationCallbacks* a, VkDescriptorPool* out) {
    static uint32_t cap = 0;
    if (!cap) {
        const char* e = getenv("PS5_FG_POOL_DESCRIPTORS");
        cap = e && atoi(e) >= 1024 ? (uint32_t)atoi(e) : 16384u;
    }
    VkDescriptorPoolCreateInfo c = *ci;
    VkDescriptorPoolSize sizes[16];
    const uint32_t n = ci->poolSizeCount < 16 ? ci->poolSizeCount : 16;
    for (uint32_t i = 0; i < n; i++) {
        sizes[i] = ci->pPoolSizes[i];
        if (sizes[i].descriptorCount > cap) sizes[i].descriptorCount = cap;
    }
    c.poolSizeCount = n;
    c.pPoolSizes = sizes;
    if (c.maxSets > 4096) c.maxSets = 4096;
    const VkResult r = g_create_pool(d, &c, a, out);
    say("descriptor pool: %u sets, %u descriptors a type (the backend asked %u sets, %u descriptors): %d", c.maxSets,
        cap, ci->maxSets, n ? ci->pPoolSizes[0].descriptorCount : 0, (int)r);
    return r;
}

VKAPI_ATTR VkResult VKAPI_CALL count_AllocateMemory(VkDevice d, const VkMemoryAllocateInfo* i, const VkAllocationCallbacks* a,
                                                    VkDeviceMemory* out) {
    const VkResult r = g_alloc(d, i, a, out);
    if (r == VK_SUCCESS) {
        pthread_mutex_lock(&g_mem_mu);
        g_mem_bytes += i->allocationSize;
        if (g_n_allocs < sizeof g_allocs / sizeof g_allocs[0]) g_allocs[g_n_allocs++] = {*out, i->allocationSize};
        pthread_mutex_unlock(&g_mem_mu);
    } else {
        say("vkAllocateMemory of %llu bytes failed (%d)", (unsigned long long)i->allocationSize, (int)r);
    }
    return r;
}

VKAPI_ATTR void VKAPI_CALL count_FreeMemory(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks* a) {
    pthread_mutex_lock(&g_mem_mu);
    for (unsigned k = 0; k < g_n_allocs; k++)
        if (g_allocs[k].mem == m) {
            g_mem_bytes -= g_allocs[k].size;
            g_allocs[k] = g_allocs[--g_n_allocs];
            break;
        }
    pthread_mutex_unlock(&g_mem_mu);
    g_free(d, m, a);
}

template <typename F> F instance_fn(const char* name) { return reinterpret_cast<F>(g_gipa(g_instance, name)); }
template <typename F> F device_fn(const char* name) { return reinterpret_cast<F>(g_gdpa(g_device, name)); }

// The backend's object creation, checked: a failure is logged with what was asked (the backend only says
// FFX_ERROR_BACKEND_API_ERROR).
PFN_vkCreateImage g_create_image;
PFN_vkCreateImageView g_create_view;
PFN_vkCreateBuffer g_create_buffer;
PFN_vkCreateComputePipelines g_create_pipes;
PFN_vkCreateDescriptorSetLayout g_create_dsl;
PFN_vkCreatePipelineLayout g_create_pl;
PFN_vkAllocateDescriptorSets g_alloc_sets;
PFN_vkCreateShaderModule g_create_module;
// PS5_FSR3_FG_FP16=0: the device reported to FSR without FP16 (its choice of shaders; this build's 16-bit sets alias the
// 32-bit ones, so the SPIR-V is the same either way). PS5_FSR3_FG_WAVE=32|64: every FSR pipeline asks that subgroup
// size (VkPipelineShaderStageRequiredSubgroupSizeCreateInfo) and FSR is told the device has only that size; 0 (the
// default): the driver's choice (RADV on the PS5: wave32 compute).
int g_fp16_off;
uint32_t g_wave;
VKAPI_ATTR VkResult VKAPI_CALL chk_CreateImage(VkDevice d, const VkImageCreateInfo* i, const VkAllocationCallbacks* a, VkImage* o) {
    const VkResult r = g_create_image(d, i, a, o);
    if (r != VK_SUCCESS)
        say("vkCreateImage %ux%u format %d usage 0x%x flags 0x%x mips %u failed (%d)", i->extent.width, i->extent.height,
            (int)i->format, (unsigned)i->usage, (unsigned)i->flags, i->mipLevels, (int)r);
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL chk_CreateImageView(VkDevice d, const VkImageViewCreateInfo* i, const VkAllocationCallbacks* a,
                                                   VkImageView* o) {
    const VkResult r = g_create_view(d, i, a, o);
    if (r != VK_SUCCESS) say("vkCreateImageView format %d failed (%d)", (int)i->format, (int)r);
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL chk_CreateBuffer(VkDevice d, const VkBufferCreateInfo* i, const VkAllocationCallbacks* a, VkBuffer* o) {
    const VkResult r = g_create_buffer(d, i, a, o);
    if (r != VK_SUCCESS) say("vkCreateBuffer %llu bytes usage 0x%x failed (%d)", (unsigned long long)i->size, (unsigned)i->usage, (int)r);
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL chk_CreateComputePipelines(VkDevice d, VkPipelineCache c, uint32_t n, const VkComputePipelineCreateInfo* i,
                                                          const VkAllocationCallbacks* a, VkPipeline* o) {
    VkComputePipelineCreateInfo ci[8];
    VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rs[8];
    if (g_wave && n <= 8) {   // PS5_FSR3_FG_WAVE: the subgroup size asked of each pipeline (unless it asks one)
        for (uint32_t k = 0; k < n; k++) {
            ci[k] = i[k];
            int has = 0;
            for (const VkBaseInStructure* x = static_cast<const VkBaseInStructure*>(ci[k].stage.pNext); x; x = x->pNext)
                has |= x->sType == VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO;
            if (has) continue;
            memset(&rs[k], 0, sizeof rs[k]);
            rs[k].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO;
            rs[k].pNext = const_cast<void*>(ci[k].stage.pNext);
            rs[k].requiredSubgroupSize = g_wave;
            ci[k].stage.pNext = &rs[k];
        }
        i = ci;
    }
    const VkResult r = g_create_pipes(d, c, n, i, a, o);
    if (r != VK_SUCCESS) say("vkCreateComputePipelines (entry %s) failed (%d)", n ? i[0].stage.pName : "?", (int)r);
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL chk_CreateDescriptorSetLayout(VkDevice d, const VkDescriptorSetLayoutCreateInfo* i,
                                                             const VkAllocationCallbacks* a, VkDescriptorSetLayout* o) {
    const VkResult r = g_create_dsl(d, i, a, o);
    if (r != VK_SUCCESS) say("vkCreateDescriptorSetLayout (%u bindings) failed (%d)", i->bindingCount, (int)r);
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL chk_CreatePipelineLayout(VkDevice d, const VkPipelineLayoutCreateInfo* i, const VkAllocationCallbacks* a,
                                                        VkPipelineLayout* o) {
    const VkResult r = g_create_pl(d, i, a, o);
    if (r != VK_SUCCESS) say("vkCreatePipelineLayout failed (%d)", (int)r);
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL chk_AllocateDescriptorSets(VkDevice d, const VkDescriptorSetAllocateInfo* i, VkDescriptorSet* o) {
    const VkResult r = g_alloc_sets(d, i, o);
    if (r != VK_SUCCESS) {
        static unsigned logs;
        if (logs++ < 4) say("vkAllocateDescriptorSets failed (%d)", (int)r);
    }
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL chk_CreateShaderModule(VkDevice d, const VkShaderModuleCreateInfo* i, const VkAllocationCallbacks* a,
                                                      VkShaderModule* o) {
    const VkResult r = g_create_module(d, i, a, o);
    if (r != VK_SUCCESS) say("vkCreateShaderModule (%u bytes) failed (%d)", (unsigned)i->codeSize, (int)r);
    return r;
}

enum { SH_OF_VECTOR, SH_OF_SCD, SH_DILATED_DEPTH, SH_DILATED_MV = SH_DILATED_DEPTH + 2, SH_RECON_DEPTH = SH_DILATED_MV + 2,
       SH_COUNT = SH_RECON_DEPTH + 2 };

struct State {
    int ready;
    unsigned w, h;
    VkPhysicalDevice physical;
    VkDeviceContext devctx;
    FfxInterface shared_if, fi_if;
    void* shared_scratch;
    void* fi_scratch;
    uint32_t shared_ctx;
    int have_shared_ctx, have_of, have_fi;
    FfxResourceInternal shared[SH_COUNT];
    int have_res[SH_COUNT];
    uint32_t toggle;
    VkImage out;
    VkDeviceMemory out_mem;
    int out_ready;
    unsigned long long dispatches;   // interpolations recorded since the contexts were made
};
State g;
FfxOpticalflowContext g_of;              // AMD's opaque contexts (512 KiB each)
FfxFrameInterpolationContext g_fi;

FfxApiResource image_res(VkImage image, uint32_t format, unsigned w, unsigned h, uint32_t usage, uint32_t state) {
    FfxApiResource r;
    memset(&r, 0, sizeof r);
    r.resource = reinterpret_cast<void*>(image);
    r.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D;
    r.description.format = format;
    r.description.width = w;
    r.description.height = h;
    r.description.depth = 1;
    r.description.mipCount = 1;
    r.description.flags = FFX_API_RESOURCE_FLAGS_NONE;
    r.description.usage = usage;
    r.state = state;
    return r;
}

FfxApiResource shared_res(int i) { return g.shared_if.fpGetResource(&g.shared_if, g.shared[i]); }

bool make_output(void) {
    VkImageCreateInfo info;
    memset(&info, 0, sizeof info);
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = VK_FORMAT_R8G8B8A8_UNORM;
    info.extent = {g.w, g.h, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (device_fn<PFN_vkCreateImage>("vkCreateImage")(g_device, &info, nullptr, &g.out) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    device_fn<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(g_device, g.out, &req);
    VkPhysicalDeviceMemoryProperties props;
    instance_fn<PFN_vkGetPhysicalDeviceMemoryProperties>("vkGetPhysicalDeviceMemoryProperties")(g.physical, &props);
    uint32_t type = UINT32_MAX;
    for (uint32_t t = 0; t < props.memoryTypeCount && type == UINT32_MAX; t++)
        if ((req.memoryTypeBits & (1u << t)) && (props.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            type = t;
    if (type == UINT32_MAX) return false;
    VkMemoryAllocateInfo alloc;
    memset(&alloc, 0, sizeof alloc);
    alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = type;
    if (count_AllocateMemory(g_device, &alloc, nullptr, &g.out_mem) != VK_SUCCESS) return false;
    return device_fn<PFN_vkBindImageMemory>("vkBindImageMemory")(g_device, g.out, g.out_mem, 0) == VK_SUCCESS;
}

bool make_shared(int index, const FfxCreateResourceDescription* d, const wchar_t* name) {
    FfxCreateResourceDescription c = *d;
    if (name) c.name = name;
    const FfxErrorCode e = g.shared_if.fpCreateResource(&g.shared_if, &c, g.shared_ctx, &g.shared[index]);
    if (e != FFX_OK) {
        say("shared resource %d not made (ffx %d)", index, (int)e);
        return false;
    }
    g.have_res[index] = 1;
    return true;
}

// --- the generated frame made opaque --------------------------------------------------------------------------------
// FSR 3's interpolation and inpainting passes write their colour as RGB only (rw_output is a RWTexture2D<float3>: the
// SPIR-V stores a vec3). RDNA's image stores write 0 into the components a shader does not give (ACO, RADV's compiler:
// "components not in dmask receive zero" on GFX6 to GFX11.5), so every frame FSR generated had alpha 0 -- and the
// PS5's video out shows a pixel of alpha 0 as black (the game's own present writes alpha 1 everywhere: ld_pp_copy's
// "opaque"). FSR's debug view writes alpha 1, which is why its panels were the only generated pixels seen; on a PC
// the swap chain ignores alpha. This pass sets the output's alpha to 1 (PS5_FSR3_FG_ALPHA=0: left as FSR wrote it).
//
// fg_alpha.hlsl, compiled by the Vulkan SDK 1.4.363's DXC 1.9 (dxc -T cs_6_0 -E CS -spirv -fspv-target-env=vulkan1.1 -O3):
//   [[vk::binding(0, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> img;
//   [numthreads(8, 8, 1)] void CS(uint2 id : SV_DispatchThreadID)
//   { uint w, h; img.GetDimensions(w, h); if (id.x < w && id.y < h) img[id] = float4(img[id].rgb, 1.0); }
const uint32_t k_alpha_spv[] = {
    0x07230203, 0x00010300, 0x000e0000, 0x00000028, 0x00000000, 0x00020011, 0x00000001, 0x00020011,
    0x00000032, 0x0003000e, 0x00000000, 0x00000001, 0x0005000f, 0x00000005, 0x00000001, 0x00005343,
    0x00000002, 0x00060010, 0x00000001, 0x00000011, 0x00000008, 0x00000008, 0x00000001, 0x00030003,
    0x00000005, 0x00000258, 0x00060005, 0x00000003, 0x65707974, 0x2e64322e, 0x67616d69, 0x00000065,
    0x00030005, 0x00000004, 0x00676d69, 0x00030005, 0x00000001, 0x00005343, 0x00040047, 0x00000002,
    0x0000000b, 0x0000001c, 0x00040047, 0x00000004, 0x00000022, 0x00000000, 0x00040047, 0x00000004,
    0x00000021, 0x00000000, 0x00020014, 0x00000005, 0x0003002a, 0x00000005, 0x00000006, 0x00030016,
    0x00000007, 0x00000020, 0x0004002b, 0x00000007, 0x00000008, 0x3f800000, 0x00090019, 0x00000003,
    0x00000007, 0x00000001, 0x00000002, 0x00000000, 0x00000000, 0x00000002, 0x00000004, 0x00040020,
    0x00000009, 0x00000000, 0x00000003, 0x00040015, 0x0000000a, 0x00000020, 0x00000000, 0x00040017,
    0x0000000b, 0x0000000a, 0x00000003, 0x00040020, 0x0000000c, 0x00000001, 0x0000000b, 0x00020013,
    0x0000000d, 0x00030021, 0x0000000e, 0x0000000d, 0x00040017, 0x0000000f, 0x0000000a, 0x00000002,
    0x00040017, 0x00000010, 0x00000007, 0x00000004, 0x0004003b, 0x00000009, 0x00000004, 0x00000000,
    0x0004003b, 0x0000000c, 0x00000002, 0x00000001, 0x00050036, 0x0000000d, 0x00000001, 0x00000000,
    0x0000000e, 0x000200f8, 0x00000011, 0x0004003d, 0x0000000b, 0x00000012, 0x00000002, 0x0007004f,
    0x0000000f, 0x00000013, 0x00000012, 0x00000012, 0x00000000, 0x00000001, 0x0004003d, 0x00000003,
    0x00000014, 0x00000004, 0x00040068, 0x0000000f, 0x00000015, 0x00000014, 0x00050051, 0x0000000a,
    0x00000016, 0x00000015, 0x00000000, 0x00050051, 0x0000000a, 0x00000017, 0x00000015, 0x00000001,
    0x00050051, 0x0000000a, 0x00000018, 0x00000012, 0x00000000, 0x000500b0, 0x00000005, 0x00000019,
    0x00000018, 0x00000016, 0x000300f7, 0x0000001a, 0x00000000, 0x000400fa, 0x00000019, 0x0000001b,
    0x0000001a, 0x000200f8, 0x0000001b, 0x00050051, 0x0000000a, 0x0000001c, 0x00000012, 0x00000001,
    0x000500b0, 0x00000005, 0x0000001d, 0x0000001c, 0x00000017, 0x000200f9, 0x0000001a, 0x000200f8,
    0x0000001a, 0x000700f5, 0x00000005, 0x0000001e, 0x00000006, 0x00000011, 0x0000001d, 0x0000001b,
    0x000300f7, 0x0000001f, 0x00000000, 0x000400fa, 0x0000001e, 0x00000020, 0x0000001f, 0x000200f8,
    0x00000020, 0x0004003d, 0x00000003, 0x00000021, 0x00000004, 0x00060062, 0x00000010, 0x00000022,
    0x00000021, 0x00000013, 0x00000000, 0x00050051, 0x00000007, 0x00000023, 0x00000022, 0x00000000,
    0x00050051, 0x00000007, 0x00000024, 0x00000022, 0x00000001, 0x00050051, 0x00000007, 0x00000025,
    0x00000022, 0x00000002, 0x00070050, 0x00000010, 0x00000026, 0x00000023, 0x00000024, 0x00000025,
    0x00000008, 0x0004003d, 0x00000003, 0x00000027, 0x00000004, 0x00050063, 0x00000027, 0x00000013,
    0x00000026, 0x00000000, 0x000200f9, 0x0000001f, 0x000200f8, 0x0000001f, 0x000100fd, 0x00010038,
};

struct Fn {
    PFN_vkCmdPipelineBarrier barrier;
    PFN_vkCmdBindPipeline bind_pipe;
    PFN_vkCmdBindDescriptorSets bind_sets;
    PFN_vkCmdDispatch dispatch;
    PFN_vkCmdCopyImageToBuffer copy_to_buffer;
    PFN_vkInvalidateMappedMemoryRanges invalidate;
};
Fn fn;

struct Alpha {
    int on;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout layout;
    VkShaderModule module;
    VkPipeline pipe;
    VkDescriptorPool pool;
    VkDescriptorSet set;
    VkImageView view;
};
Alpha g_alpha;

long env_long(const char* name, long def) {
    const char* e = getenv(name);
    return e && *e ? strtol(e, nullptr, 10) : def;
}

unsigned long long now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000ull + (unsigned long long)ts.tv_nsec / 1000ull;
}

void image_barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags src_stage,
                   VkAccessFlags src_access, VkPipelineStageFlags dst_stage, VkAccessFlags dst_access) {
    VkImageMemoryBarrier b;
    memset(&b, 0, sizeof b);
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = 1;
    fn.barrier(cmd, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void free_alpha(void) {
    const VkDevice d = g_device;
    if (g_alpha.view) device_fn<PFN_vkDestroyImageView>("vkDestroyImageView")(d, g_alpha.view, nullptr);
    if (g_alpha.pool) device_fn<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(d, g_alpha.pool, nullptr);
    if (g_alpha.pipe) device_fn<PFN_vkDestroyPipeline>("vkDestroyPipeline")(d, g_alpha.pipe, nullptr);
    if (g_alpha.module) device_fn<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(d, g_alpha.module, nullptr);
    if (g_alpha.layout) device_fn<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(d, g_alpha.layout, nullptr);
    if (g_alpha.dsl) device_fn<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(d, g_alpha.dsl, nullptr);
    memset(&g_alpha, 0, sizeof g_alpha);
}

// The pass's pipeline and its one descriptor (our output image as a storage image, in GENERAL).
bool make_alpha(void) {
    const VkDevice d = g_device;
    VkDescriptorSetLayoutBinding bind;
    memset(&bind, 0, sizeof bind);
    bind.binding = 0;
    bind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    bind.descriptorCount = 1;
    bind.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo li;
    memset(&li, 0, sizeof li);
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 1;
    li.pBindings = &bind;
    if (device_fn<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(d, &li, nullptr, &g_alpha.dsl) != VK_SUCCESS)
        return false;
    VkPipelineLayoutCreateInfo pli;
    memset(&pli, 0, sizeof pli);
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &g_alpha.dsl;
    if (device_fn<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(d, &pli, nullptr, &g_alpha.layout) != VK_SUCCESS)
        return false;
    VkShaderModuleCreateInfo mi;
    memset(&mi, 0, sizeof mi);
    mi.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    mi.codeSize = sizeof k_alpha_spv;
    mi.pCode = k_alpha_spv;
    if (device_fn<PFN_vkCreateShaderModule>("vkCreateShaderModule")(d, &mi, nullptr, &g_alpha.module) != VK_SUCCESS) return false;
    VkComputePipelineCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = g_alpha.module;
    ci.stage.pName = "CS";
    ci.layout = g_alpha.layout;
    if (device_fn<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(d, VK_NULL_HANDLE, 1, &ci, nullptr, &g_alpha.pipe) !=
        VK_SUCCESS)
        return false;
    VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1};
    VkDescriptorPoolCreateInfo pi;
    memset(&pi, 0, sizeof pi);
    pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pi.maxSets = 1;
    pi.poolSizeCount = 1;
    pi.pPoolSizes = &ps;
    if (g_create_pool(d, &pi, nullptr, &g_alpha.pool) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo ai;
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = g_alpha.pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &g_alpha.dsl;
    if (device_fn<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(d, &ai, &g_alpha.set) != VK_SUCCESS) return false;
    VkImageViewCreateInfo vi;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = g.out;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    if (device_fn<PFN_vkCreateImageView>("vkCreateImageView")(d, &vi, nullptr, &g_alpha.view) != VK_SUCCESS) return false;
    VkDescriptorImageInfo ii = {VK_NULL_HANDLE, g_alpha.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w;
    memset(&w, 0, sizeof w);
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = g_alpha.set;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w.pImageInfo = &ii;
    device_fn<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(d, 1, &w, 0, nullptr);
    return true;
}

// Our output (FSR leaves it in TRANSFER_SRC_OPTIMAL after its compute writes) made opaque, and left there again.
void record_alpha(VkCommandBuffer cmd) {
    image_barrier(cmd, g.out, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                  VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                  VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    fn.bind_pipe(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_alpha.pipe);
    fn.bind_sets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_alpha.layout, 0, 1, &g_alpha.set, 0, nullptr);
    fn.dispatch(cmd, (g.w + 7) / 8, (g.h + 7) / 8, 1);
    image_barrier(cmd, g.out, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                  VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
}

// --- diagnostics (all off unless asked) -----------------------------------------------------------------------------
// PS5_FSR3_FG_SELFTEST=1: at the 1st interpolation after the contexts were made (a reset: FSR copies the real frame)
// and at the 10th (=N: at the Nth only), a grid of 24 x 14 texels of every stage -- the real frame, our depth and
// motion, FSR's dilated depth and motion, its reconstructed previous depth, the optical flow's vectors, the generated
// frame as FSR wrote it and after the alpha pass -- is copied to host memory and, once the GPU is done with that
// command buffer, logged stage by stage (all zero or not, NaNs, ranges, means, alpha).
// PS5_FSR3_FG_SHOT=<s>[,<s>...][,file]: at those seconds after the first generated frame -- and, with "file",
// whenever /data/GOWA/fgshot appears (looked for once a second, removed when taken) -- the generated frame (as FSR
// wrote it), the real frame of the same present, and FSR's dilated depth and motion (false colour) are copied to host
// memory and written by a thread of their own as /data/GOWA/shots/fg_<frame>_{gen,real,depth,mv}.ppm, one log line a
// file, with our own depth and motion beside them (_depthin, _mvin: what FSR was given). PS5_FSR3_FG_SHOT_DIR and
// PS5_FSR3_FG_SHOT_FILE: other places. PS5_FSR3_FG_SHOT_T=<t> (or the trigger file's content): only a generated frame
// at that place (0.333, 0.667: two generated frames a real frame; files fg_<frame>_t333_*); "pair": both generated
// frames of one real frame (_gen at a third, _gen2 at two thirds) with the real frame and FSR's depth and motion.
enum Kind { K_NONE, K_RGBA8, K_R32F, K_RG16F, K_DEPTH_U32, K_RG16I };

struct Stage {
    const char* name;
    VkImage image;
    VkImageLayout layout;
    unsigned w, h;
    Kind kind;
    float px_x, px_y;   // motion: the values' scale to pixels (1 for pixels; the size for FSR's UV units)
    const char* tag;    // a capture's file name part
};

Kind kind_of(uint32_t format) {
    switch (format) {
    case FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM: return K_RGBA8;
    case FFX_API_SURFACE_FORMAT_R32_FLOAT: return K_R32F;
    case FFX_API_SURFACE_FORMAT_R16G16_FLOAT: return K_RG16F;
    case FFX_API_SURFACE_FORMAT_R32_UINT: return K_DEPTH_U32;   // the reconstructed depth: a float's bits (atomic min)
    case FFX_API_SURFACE_FORMAT_R16G16_SINT: return K_RG16I;
    default: return K_NONE;
    }
}

// The layout an FFX state means (the VK backend's getVKImageLayoutFromResourceState).
VkImageLayout layout_of(uint32_t state) {
    switch (state) {
    case FFX_API_RESOURCE_STATE_COMPUTE_READ:
    case FFX_API_RESOURCE_STATE_PIXEL_READ:
    case FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ: return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    case FFX_API_RESOURCE_STATE_COPY_SRC: return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    case FFX_API_RESOURCE_STATE_COPY_DEST: return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    case FFX_API_RESOURCE_STATE_PRESENT: return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    case FFX_API_RESOURCE_STATE_RENDER_TARGET: return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    default: return VK_IMAGE_LAYOUT_GENERAL;   // COMMON, UNORDERED_ACCESS, GENERIC_READ
    }
}

// The stages of this frame (after FSR's dispatch: every image in the layout it was left in). t: this frame's set of
// FSR's double-buffered resources. full: the six of a capture (generated, real, FSR's dilated depth and motion, our
// depth and motion).
unsigned frame_stages(const ps5_fg_frame* f, int t, int full, Stage* out) {
    unsigned n = 0;
    const Stage gen = {"generated frame (as FSR wrote it)", g.out, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g.w, g.h, K_RGBA8, 1, 1,
                       "gen"};
    const Stage real = {"real frame (the back buffer)", f->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g.w, g.h, K_RGBA8, 1, 1,
                        "real"};
    const Stage din = {"depth in (ours)", f->depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, g.w, g.h, K_R32F, 1, 1, "depthin"};
    const Stage min_ = {"motion in (ours)", f->motion, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, g.w, g.h, K_RG16F, 1, 1, "mvin"};
    if (full) {
        out[n++] = gen;
        out[n++] = real;
    } else {
        out[n++] = real;
        out[n++] = din;
        out[n++] = min_;
    }
    static const struct { int index, uv; const char* name; const char* tag; } sh[] = {
        {SH_DILATED_DEPTH, 0, "FSR dilated depth", "depth"},
        {SH_DILATED_MV, 1, "FSR dilated motion", "mv"},
        {SH_RECON_DEPTH, 0, "FSR reconstructed previous depth", "recon"},
        {SH_OF_VECTOR, 0, "optical flow vectors", "of"},
    };
    for (unsigned k = 0; k < (full ? 2u : 4u); k++) {
        const int i = sh[k].index + (sh[k].index == SH_OF_VECTOR ? 0 : t);
        if (!g.have_res[i]) continue;
        const FfxApiResource r = shared_res(i);
        const Kind kind = kind_of(r.description.format);
        if (r.description.type != FFX_API_RESOURCE_TYPE_TEXTURE2D || kind == K_NONE || !r.resource) continue;
        out[n++] = {sh[k].name, reinterpret_cast<VkImage>(r.resource), layout_of(r.state), r.description.width,
                    r.description.height, kind, sh[k].uv ? (float)r.description.width : 1.0f,
                    sh[k].uv ? (float)r.description.height : 1.0f, sh[k].tag};
    }
    if (full) {
        out[n++] = din;
        out[n++] = min_;
    } else {
        out[n++] = gen;
    }
    return n;
}

struct HostBuffer {
    VkBuffer buf;
    VkDeviceMemory mem;
    uint8_t* map;
    VkDeviceSize size;
    int coherent;
};

void free_host_buffer(HostBuffer* hb) {
    if (hb->map) device_fn<PFN_vkUnmapMemory>("vkUnmapMemory")(g_device, hb->mem);
    if (hb->buf) device_fn<PFN_vkDestroyBuffer>("vkDestroyBuffer")(g_device, hb->buf, nullptr);
    if (hb->mem) g_free(g_device, hb->mem, nullptr);
    memset(hb, 0, sizeof *hb);
}

// A buffer the GPU copies into and we read (host-visible, cached when there is such memory: it is read by the CPU).
bool make_host_buffer(HostBuffer* hb, VkDeviceSize size) {
    memset(hb, 0, sizeof *hb);
    VkBufferCreateInfo bi;
    memset(&bi, 0, sizeof bi);
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (device_fn<PFN_vkCreateBuffer>("vkCreateBuffer")(g_device, &bi, nullptr, &hb->buf) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    device_fn<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(g_device, hb->buf, &req);
    VkPhysicalDeviceMemoryProperties props;
    instance_fn<PFN_vkGetPhysicalDeviceMemoryProperties>("vkGetPhysicalDeviceMemoryProperties")(g.physical, &props);
    static const VkMemoryPropertyFlags want[2] = {VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
                                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT};
    uint32_t type = UINT32_MAX;
    for (int k = 0; k < 2 && type == UINT32_MAX; k++)
        for (uint32_t t = 0; t < props.memoryTypeCount && type == UINT32_MAX; t++)
            if ((req.memoryTypeBits & (1u << t)) && (props.memoryTypes[t].propertyFlags & want[k]) == want[k]) type = t;
    if (type == UINT32_MAX) {
        free_host_buffer(hb);
        return false;
    }
    hb->coherent = (props.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    VkMemoryAllocateInfo alloc;
    memset(&alloc, 0, sizeof alloc);
    alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = type;
    void* p = nullptr;
    if (g_alloc(g_device, &alloc, nullptr, &hb->mem) != VK_SUCCESS ||
        device_fn<PFN_vkBindBufferMemory>("vkBindBufferMemory")(g_device, hb->buf, hb->mem, 0) != VK_SUCCESS ||
        device_fn<PFN_vkMapMemory>("vkMapMemory")(g_device, hb->mem, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) {
        free_host_buffer(hb);
        return false;
    }
    hb->map = static_cast<uint8_t*>(p);
    hb->size = size;
    return true;
}

void host_buffer_read(HostBuffer* hb) {   // the GPU's writes made visible to us (non-coherent memory)
    if (hb->coherent) return;
    VkMappedMemoryRange r;
    memset(&r, 0, sizeof r);
    r.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    r.memory = hb->mem;
    r.size = VK_WHOLE_SIZE;
    fn.invalidate(g_device, 1, &r);
}

// Copies regions of s.image (left in its layout) into buf.
void copy_out(VkCommandBuffer cmd, const Stage& s, VkBuffer buf, const VkBufferImageCopy* regions, uint32_t n) {
    image_barrier(cmd, s.image, s.layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                  VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    fn.copy_to_buffer(cmd, s.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, n, regions);
    image_barrier(cmd, s.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.layout, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                  VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
}

void host_barrier(VkCommandBuffer cmd) {   // the copies, done, made visible to the host
    VkMemoryBarrier mb;
    memset(&mb, 0, sizeof mb);
    mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    fn.barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
}

float half_to_float(uint16_t h) {
    const uint32_t s = (h >> 15) & 1u, e = (h >> 10) & 31u, m = h & 1023u;
    if (e == 0) {
        const float v = ldexpf((float)m, -24);
        return s ? -v : v;
    }
    const uint32_t bits = (s << 31) | (e == 31 ? 0x7F800000u | (m << 13) : ((e + 112u) << 23) | (m << 13));
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

// What n texels (4 bytes each) of a stage hold, as one log line's text; *zero: all their bits 0.
void describe(const Stage& s, const uint8_t* p, size_t n, char* out, size_t cap, int* zero) {
    size_t nz = 0;
    for (size_t i = 0; i < n * 4; i++) nz += p[i] != 0;
    *zero = nz == 0;
    if (s.kind == K_RGBA8) {
        double sum[4] = {0, 0, 0, 0};
        unsigned amin = 255, amax = 0;
        size_t black = 0;
        for (size_t i = 0; i < n; i++) {
            const uint8_t* t = p + i * 4;
            for (int k = 0; k < 4; k++) sum[k] += t[k];
            black += !t[0] && !t[1] && !t[2];
            amin = t[3] < amin ? t[3] : amin;
            amax = t[3] > amax ? t[3] : amax;
        }
        snprintf(out, cap, "rgb mean %.3f %.3f %.3f, %.1f%% black; alpha %.2f..%.2f (mean %.2f)", sum[0] / (255.0 * n),
                 sum[1] / (255.0 * n), sum[2] / (255.0 * n), 100.0 * (double)black / (double)n, amin / 255.0, amax / 255.0,
                 sum[3] / (255.0 * n));
    } else if (s.kind == K_R32F || s.kind == K_DEPTH_U32) {
        size_t bad = 0, at0 = 0, at1 = 0, fin = 0;
        double lo = 1e30, hi = -1e30, sum = 0;
        for (size_t i = 0; i < n; i++) {
            float v;
            memcpy(&v, p + i * 4, sizeof v);
            if (!std::isfinite(v)) {
                bad++;
                continue;
            }
            at0 += v == 0.0f;
            at1 += v >= 1.0f;
            lo = v < lo ? v : lo;
            hi = v > hi ? v : hi;
            sum += v;
            fin++;
        }
        snprintf(out, cap, "%.5g..%.5g (mean %.5g), %.1f%% at 0, %.1f%% at 1 or more, %zu NaN/inf", fin ? lo : 0.0,
                 fin ? hi : 0.0, fin ? sum / (double)fin : 0.0, 100.0 * (double)at0 / (double)n,
                 100.0 * (double)at1 / (double)n, bad);
    } else if (s.kind == K_RG16F) {
        size_t bad = 0, still = 0, fin = 0;
        double lx = 1e30, hx = -1e30, ly = 1e30, hy = -1e30, len_sum = 0, len_max = 0;
        for (size_t i = 0; i < n; i++) {
            uint16_t hv[2];
            memcpy(hv, p + i * 4, sizeof hv);
            const double x = half_to_float(hv[0]) * s.px_x, y = half_to_float(hv[1]) * s.px_y;
            if (!std::isfinite(x) || !std::isfinite(y)) {
                bad++;
                continue;
            }
            still += x == 0.0 && y == 0.0;
            lx = x < lx ? x : lx;
            hx = x > hx ? x : hx;
            ly = y < ly ? y : ly;
            hy = y > hy ? y : hy;
            const double l = sqrt(x * x + y * y);
            len_sum += l;
            len_max = l > len_max ? l : len_max;
            fin++;
        }
        snprintf(out, cap, "length mean %.2f max %.2f px, x %.2f..%.2f, y %.2f..%.2f, %.1f%% zero, %zu NaN/inf",
                 fin ? len_sum / (double)fin : 0.0, len_max, fin ? lx : 0.0, fin ? hx : 0.0, fin ? ly : 0.0, fin ? hy : 0.0,
                 100.0 * (double)still / (double)n, bad);
    } else {   // K_RG16I
        int lx = 32767, hx = -32768, ly = 32767, hy = -32768;
        size_t still = 0;
        for (size_t i = 0; i < n; i++) {
            int16_t v[2];
            memcpy(v, p + i * 4, sizeof v);
            still += !v[0] && !v[1];
            lx = v[0] < lx ? v[0] : lx;
            hx = v[0] > hx ? v[0] : hx;
            ly = v[1] < ly ? v[1] : ly;
            hy = v[1] > hy ? v[1] : hy;
        }
        snprintf(out, cap, "x %d..%d, y %d..%d, %.1f%% zero", lx, hx, ly, hy, 100.0 * (double)still / (double)n);
    }
}

// The self-test.
enum { GX = 24, GY = 14, GN = GX * GY, ST_MAX = 10 };
struct SelfTest {
    unsigned long long at[2];   // the interpolations it runs at (0: none)
    HostBuffer hb;
    int pending;                // copies recorded, their command buffer not yet done
    unsigned slot;
    unsigned long long dispatch;
    int reset, alpha_pass;
    unsigned n;
    Stage st[ST_MAX];
};
SelfTest g_st;

void grid_regions(unsigned w, unsigned h, VkDeviceSize base, VkBufferImageCopy* r) {
    for (unsigned j = 0; j < GY; j++)
        for (unsigned i = 0; i < GX; i++) {
            VkBufferImageCopy& c = r[j * GX + i];
            memset(&c, 0, sizeof c);
            c.bufferOffset = base + (VkDeviceSize)(j * GX + i) * 4u;
            c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            c.imageSubresource.layerCount = 1;
            c.imageOffset.x = (int32_t)((2u * i + 1u) * w / (2u * GX));
            c.imageOffset.y = (int32_t)((2u * j + 1u) * h / (2u * GY));
            c.imageExtent = {1, 1, 1};
        }
}

void selftest_report(void) {
    host_buffer_read(&g_st.hb);
    const char* first_zero = nullptr;
    for (unsigned s = 0; s < g_st.n; s++) {
        char text[200];
        int zero = 0;
        describe(g_st.st[s], g_st.hb.map + (size_t)s * GN * 4u, GN, text, sizeof text, &zero);
        const int expected = zero && g_st.reset && g_st.st[s].kind == K_RG16I;   // no optical flow without a frame before
        say("self-test, interpolation %llu%s: %s (%ux%u): %s%s", g_st.dispatch, g_st.reset ? " (a reset)" : "",
            g_st.st[s].name, g_st.st[s].w, g_st.st[s].h, zero ? (expected ? "all zero (as at a reset); " : "ALL ZERO; ") : "",
            text);
        if (zero && !expected && !first_zero) first_zero = g_st.st[s].name;
    }
    say("self-test, interpolation %llu: %s%s", g_st.dispatch, first_zero ? "the first stage all zero: " : "no stage all zero",
        first_zero ? first_zero : "");
    for (unsigned s = 0; s < g_st.n; s++)   // the generated frame as FSR wrote it: its alpha
        if (g_st.st[s].image == g.out) {
            const uint8_t* p = g_st.hb.map + (size_t)s * GN * 4u;
            double a = 0, rgb = 0;
            for (unsigned i = 0; i < GN; i++) {
                a += p[i * 4 + 3];
                rgb += p[i * 4] + p[i * 4 + 1] + p[i * 4 + 2];
            }
            if (a / (double)GN < 2.0 && rgb > 0)
                say("self-test: the generated frame has its colour but alpha 0 (FSR writes RGB only; RDNA stores 0 in the "
                    "alpha), which the PS5's video out shows black; the alpha pass %s",
                    g_alpha.on ? "makes it 1" : "is off (PS5_FSR3_FG_ALPHA=0)");
            break;
        }
    g_st.pending = 0;
}

// The captures.
struct Shot {
    std::atomic<int> state;     // 0 free, 1 copies recorded (their command buffer not yet done), 2 being written
    std::atomic<int> file_hit;  // the trigger file was seen
    std::atomic<int> want_t;    // PS5_FSR3_FG_SHOT_T: the place to capture in thousandths (0 any, -1 the pair)
    int pair_pending;           // the pair's first frame taken: the second generated frame of that real frame next
    unsigned t_milli;           // the captured generated frame's place (thousandths)
    std::atomic<int> quit;
    HostBuffer hb;
    unsigned slot;
    Stage st[6];
    unsigned n;
    unsigned long long frame;
    float cam_near, cam_far;
    int reset;
    double at_s[16];
    unsigned n_at, next;
    int poll;
    char dir[160], file[160];
    unsigned long long first_us;
    pthread_t thread;
    int thread_on;
};
Shot g_shot;

void mkdirs(const char* path) {
    char p[160];
    snprintf(p, sizeof p, "%s", path);
    for (char* c = p + 1; *c; c++)
        if (*c == '/') {
            *c = 0;
            mkdir(p, 0777);
            *c = '/';
        }
    mkdir(p, 0777);
}

void ramp(double t, uint8_t* rgb) {   // blue, cyan, green, yellow, red
    static const double k[5][3] = {{0, 0, 255}, {0, 255, 255}, {0, 255, 0}, {255, 255, 0}, {255, 0, 0}};
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    const double x = t * 4.0;
    const int i = x >= 4.0 ? 3 : (int)x;
    const double f = x - i;
    for (int c = 0; c < 3; c++) rgb[c] = (uint8_t)(k[i][c] + (k[i + 1][c] - k[i][c]) * f + 0.5);
}

void hsv(double h, double v, uint8_t* rgb) {   // full saturation
    h = fmod(h < 0 ? h + 360.0 : h, 360.0) / 60.0;
    const int i = (int)h;
    const double f = h - i, q = v * (1 - f), t = v * f;
    double r = v, g2 = t, b = 0;
    switch (i) {
    case 1: r = q; g2 = v; break;
    case 2: r = 0; g2 = v; b = t; break;
    case 3: r = 0; g2 = q; b = v; break;
    case 4: r = t; g2 = 0; b = v; break;
    case 5: r = v; g2 = 0; b = q; break;
    default: break;
    }
    rgb[0] = (uint8_t)(r * 255 + 0.5);
    rgb[1] = (uint8_t)(g2 * 255 + 0.5);
    rgb[2] = (uint8_t)(b * 255 + 0.5);
}

// One stage of the capture as a PPM (the colour images as they are; depth and motion in false colour).
void write_stage(const Stage& s, const uint8_t* p, const char* tag) {
    const size_t n = (size_t)s.w * s.h;
    uint8_t* rgb = static_cast<uint8_t*>(malloc(n * 3));
    if (!rgb) return;
    const double nr = g_shot.cam_near > 0 ? g_shot.cam_near : 0.25, fr = g_shot.cam_far > nr ? g_shot.cam_far : 625.0;
    for (size_t i = 0; i < n; i++) {
        const uint8_t* t = p + i * 4;
        uint8_t* o = rgb + i * 3;
        if (s.kind == K_RGBA8) {
            o[0] = t[0];
            o[1] = t[1];
            o[2] = t[2];
        } else if (s.kind == K_R32F) {   // standard depth (0 near): the distance on a log scale, near blue .. far red
            float d;
            memcpy(&d, t, sizeof d);
            if (!std::isfinite(d)) { o[0] = 255; o[1] = 0; o[2] = 255; }        // NaN/inf: magenta
            else if (d >= 1.0f) { o[0] = o[1] = o[2] = 24; }                    // the far plane (sky): dark grey
            else if (d <= 0.0f) { o[0] = o[1] = o[2] = 255; }                   // at the near plane: white
            else {
                const double z = nr * fr / (fr - d * (fr - nr));
                ramp(log(z / nr) / log(fr / nr), o);
            }
        } else {   // motion (FSR's UV units): hue the direction, brightness the length (32 px and more: full)
            uint16_t hv[2];
            memcpy(hv, t, sizeof hv);
            const double x = half_to_float(hv[0]) * s.px_x, y = half_to_float(hv[1]) * s.px_y;
            if (!std::isfinite(x) || !std::isfinite(y)) { o[0] = o[1] = o[2] = 255; }   // NaN/inf: white
            else {
                const double l = sqrt(x * x + y * y);
                hsv(atan2(y, x) * 57.29578, l >= 32.0 ? 1.0 : l / 32.0, o);
            }
        }
    }
    char path[220], tmp[230];
    if (g_shot.t_milli && g_shot.t_milli != 500)   // not halfway: the place in the name
        snprintf(path, sizeof path, "%s/fg_%06llu_t%03u_%s.ppm", g_shot.dir, g_shot.frame, g_shot.t_milli, tag);
    else
        snprintf(path, sizeof path, "%s/fg_%06llu_%s.ppm", g_shot.dir, g_shot.frame, tag);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE* f = fopen(tmp, "wb");
    int ok = f != nullptr;
    if (f) {
        fprintf(f, "P6\n%u %u\n255\n", s.w, s.h);
        ok = fwrite(rgb, 1, n * 3, f) == n * 3;
        ok = (fclose(f) == 0) && ok;
        ok = ok && rename(tmp, path) == 0;
        if (!ok) unlink(tmp);
    }
    free(rgb);
    char text[200];
    int zero = 0;
    describe(s, p, n, text, sizeof text, &zero);
    if (ok)
        say("shot %s: %s, %ux%u%s: %s%s", path, s.name, s.w, s.h, g_shot.reset ? " (a reset: FSR copies the real frame)" : "",
            zero ? "ALL ZERO; " : "", text);
    else
        say("shot %s: could not be written", path);
}

void* shot_thread(void*) {
    if (ps4_kit_name_thread) ps4_kit_name_thread("fsr3 fg shots");
    unsigned naps = 0;
    while (!g_shot.quit.load()) {
        if (g_shot.state.load() == 2) {
            host_buffer_read(&g_shot.hb);
            mkdirs(g_shot.dir);
            size_t off = 0;
            for (unsigned s = 0; s < g_shot.n; s++) {
                write_stage(g_shot.st[s], g_shot.hb.map + off, g_shot.st[s].tag ? g_shot.st[s].tag : "x");
                off += (size_t)g_shot.st[s].w * g_shot.st[s].h * 4u;
            }
            g_shot.state.store(0);
        }
        if (g_shot.poll && ++naps >= 10) {   // once a second
            naps = 0;
            struct stat st;
            if (stat(g_shot.file, &st) == 0) {
                if (FILE* tf = fopen(g_shot.file, "rb")) {   // "0.667", "pair": the place to take (PS5_FSR3_FG_SHOT_T)
                    char b[16] = {0};
                    const size_t got = fread(b, 1, sizeof b - 1, tf);
                    fclose(tf);
                    b[got] = 0;
                    const double v = atof(b);
                    if (!strncmp(b, "pair", 4)) g_shot.want_t.store(-1);
                    else if (v > 0.0 && v < 1.0) g_shot.want_t.store((int)lround(v * 1000.0));
                    else if (got && b[0] == '0') g_shot.want_t.store(0);
                }
                unlink(g_shot.file);
                g_shot.file_hit.store(1);
                say("shot asked by %s: the next generated frame", g_shot.file);
            }
        }
        struct timespec ts = {0, 100000000};
        nanosleep(&ts, nullptr);
    }
    return nullptr;
}

void diag_release(void) {
    if (g_shot.thread_on) {
        g_shot.quit.store(1);
        pthread_join(g_shot.thread, nullptr);
        g_shot.thread_on = 0;
    }
    free_host_buffer(&g_shot.hb);
    free_host_buffer(&g_st.hb);
    g_st.pending = 0;
    g_shot.state.store(0);
}

void diag_init(void) {
    const long st = env_long("PS5_FSR3_FG_SELFTEST", 0);
    if (st > 0) {
        g_st.at[0] = st == 1 ? 1ull : (unsigned long long)st;
        g_st.at[1] = st == 1 ? 10ull : 0ull;
        if (make_host_buffer(&g_st.hb, (VkDeviceSize)ST_MAX * GN * 4u))
            say("self-test armed: interpolation %llu%s (PS5_FSR3_FG_SELFTEST)", g_st.at[0], st == 1 ? " and 10" : "");
        else
            say("self-test: no host-visible buffer, off");
    }
    const char* e = getenv("PS5_FSR3_FG_SHOT");
    if (!e || !*e || !strcmp(e, "0")) return;
    char list[200];
    snprintf(list, sizeof list, "%s", e);
    g_shot.n_at = 0;
    g_shot.poll = 0;
    for (char* tok = strtok(list, ", "); tok; tok = strtok(nullptr, ", ")) {
        if (!strcmp(tok, "file")) g_shot.poll = 1;
        else if (g_shot.n_at < 16) g_shot.at_s[g_shot.n_at++] = atof(tok);
    }
    for (unsigned i = 1; i < g_shot.n_at; i++)   // in order
        for (unsigned j = i; j > 0 && g_shot.at_s[j] < g_shot.at_s[j - 1]; j--) {
            const double t = g_shot.at_s[j];
            g_shot.at_s[j] = g_shot.at_s[j - 1];
            g_shot.at_s[j - 1] = t;
        }
    const char* dir = getenv("PS5_FSR3_FG_SHOT_DIR");
    const char* file = getenv("PS5_FSR3_FG_SHOT_FILE");
    snprintf(g_shot.dir, sizeof g_shot.dir, "%s", dir && *dir ? dir : "/data/GOWA/shots");
    snprintf(g_shot.file, sizeof g_shot.file, "%s", file && *file ? file : "/data/GOWA/fgshot");
    {
        const char* tw = getenv("PS5_FSR3_FG_SHOT_T");
        g_shot.want_t.store(!tw ? 0 : !strncmp(tw, "pair", 4) ? -1 : (int)lround(atof(tw) * 1000.0));
        g_shot.pair_pending = 0;
    }
    const VkDeviceSize bytes = (VkDeviceSize)g.w * g.h * 4u * 6u;   // six images of 4 bytes a texel
    if (!make_host_buffer(&g_shot.hb, bytes)) {
        say("captures: no host-visible buffer of %.1f MiB, off", (double)bytes / (1024.0 * 1024.0));
        return;
    }
    g_shot.quit.store(0);
    g_shot.thread_on = pthread_create(&g_shot.thread, nullptr, shot_thread, nullptr) == 0;
    if (!g_shot.thread_on) {
        free_host_buffer(&g_shot.hb);
        say("captures: no thread, off");
        return;
    }
    char when[200] = "";
    size_t k = 0;
    for (unsigned i = 0; i < g_shot.n_at && k < 120; i++)
        k += (size_t)snprintf(when + k, sizeof when - k, "%s%.1f", i ? ", " : "at ", g_shot.at_s[i]);
    if (g_shot.n_at) snprintf(when + k, sizeof when - k, " s after the first generated frame%s", g_shot.poll ? "; " : "");
    say("captures armed (PS5_FSR3_FG_SHOT): %s%s%s -> %s (%.1f MiB of host memory)", when,
        g_shot.poll ? "when this file appears: " : "", g_shot.poll ? g_shot.file : "", g_shot.dir,
        (double)bytes / (1024.0 * 1024.0));
}

// After FSR's dispatch: the self-test's and a capture's copies, and the alpha pass.
void after_dispatch(VkCommandBuffer cmd, const ps5_fg_frame* f, int t) {
    const unsigned long long d = g.dispatches;
    int copied = 0;
    static VkBufferImageCopy r[GN];   // (one recording at a time: under the swap chain's lock)
    if (!g_shot.first_us) g_shot.first_us = now_us();
    if (g_st.hb.map && !g_st.pending && (d == g_st.at[0] || d == g_st.at[1])) {
        g_st.n = frame_stages(f, t, 0, g_st.st);
        for (unsigned s = 0; s < g_st.n; s++) {
            grid_regions(g_st.st[s].w, g_st.st[s].h, (VkDeviceSize)s * GN * 4u, r);
            copy_out(cmd, g_st.st[s], g_st.hb.buf, r, GN);
        }
        g_st.pending = 1;
        g_st.slot = f->slot;
        g_st.dispatch = d;
        g_st.reset = f->reset;
        copied = 1;
    }
    const int place = (int)lroundf((f->t > 0.0f ? f->t : 0.5f) * 1000.0f), want = g_shot.want_t.load();
    const int place_ok = want == 0 || (want < 0 ? f->more != 0 : place > want - 10 && place < want + 10);
    if (g_shot.hb.map && g_shot.state.load() == 1 && g_shot.pair_pending && g_shot.frame == f->frame_id &&
        g_shot.n < 6) {   // the pair's second generated frame (same real frame, same command buffer)
        VkDeviceSize off = 0;
        for (unsigned s = 0; s < g_shot.n; s++) off += (VkDeviceSize)g_shot.st[s].w * g_shot.st[s].h * 4u;
        g_shot.st[g_shot.n] = {"second generated frame (as FSR wrote it)", g.out, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               g.w, g.h, K_RGBA8, 1, 1, "gen2"};
        VkBufferImageCopy whole;
        memset(&whole, 0, sizeof whole);
        whole.bufferOffset = off;
        whole.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        whole.imageSubresource.layerCount = 1;
        whole.imageExtent = {g.w, g.h, 1};
        copy_out(cmd, g_shot.st[g_shot.n], g_shot.hb.buf, &whole, 1);
        g_shot.n++;
        g_shot.pair_pending = 0;
        copied = 1;
    }
    if (g_shot.hb.map && g_shot.state.load() == 0 && place_ok) {
        const unsigned long long now = now_us();
        const int due = g_shot.next < g_shot.n_at && (double)(now - g_shot.first_us) >= g_shot.at_s[g_shot.next] * 1e6;
        if (due || g_shot.file_hit.load()) {
            while (g_shot.next < g_shot.n_at && (double)(now - g_shot.first_us) >= g_shot.at_s[g_shot.next] * 1e6) g_shot.next++;
            g_shot.file_hit.store(0);
            g_shot.n = frame_stages(f, t, 1, g_shot.st);
            g_shot.pair_pending = want < 0 && f->more;
            if (g_shot.pair_pending && g_shot.n > 4) g_shot.n = 4;   // room for the second generated frame (6 images)
            g_shot.t_milli = (unsigned)place;
            VkDeviceSize off = 0;
            for (unsigned s = 0; s < g_shot.n; s++) {
                VkBufferImageCopy whole;
                memset(&whole, 0, sizeof whole);
                whole.bufferOffset = off;
                whole.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                whole.imageSubresource.layerCount = 1;
                whole.imageExtent = {g_shot.st[s].w, g_shot.st[s].h, 1};
                copy_out(cmd, g_shot.st[s], g_shot.hb.buf, &whole, 1);
                off += (VkDeviceSize)g_shot.st[s].w * g_shot.st[s].h * 4u;
            }
            g_shot.slot = f->slot;
            g_shot.frame = f->frame_id;
            g_shot.cam_near = f->cam_near;
            g_shot.cam_far = f->cam_far;
            g_shot.reset = f->reset;
            g_shot.state.store(1);
            copied = 1;
        }
    }
    if (g_alpha.on) record_alpha(cmd);
    if (g_st.pending && g_st.dispatch == d && g_st.n < ST_MAX) {   // the generated frame again, after the alpha pass
        Stage s = g_st.st[g_st.n - 1];
        s.name = g_alpha.on ? "generated frame (after the alpha pass)" : "generated frame (PS5_FSR3_FG_ALPHA=0: no pass)";
        grid_regions(s.w, s.h, (VkDeviceSize)g_st.n * GN * 4u, r);
        copy_out(cmd, s, g_st.hb.buf, r, GN);
        g_st.st[g_st.n++] = s;
    }
    if (copied) host_barrier(cmd);
}

void release_all(void) {
    diag_release();
    free_alpha();
    for (int i = 0; i < SH_COUNT; i++)
        if (g.have_res[i]) {
            g.shared_if.fpDestroyResource(&g.shared_if, g.shared[i], g.shared_ctx);
            g.have_res[i] = 0;
        }
    if (g.have_fi) ffxFrameInterpolationContextDestroy(&g_fi);
    if (g.have_of) ffxOpticalflowContextDestroy(&g_of);
    if (g.have_shared_ctx) g.shared_if.fpDestroyBackendContext(&g.shared_if, g.shared_ctx);
    g.have_fi = g.have_of = g.have_shared_ctx = 0;
    if (g.out) device_fn<PFN_vkDestroyImage>("vkDestroyImage")(g_device, g.out, nullptr);
    if (g.out_mem) count_FreeMemory(g_device, g.out_mem, nullptr);
    g.out = VK_NULL_HANDLE;
    g.out_mem = VK_NULL_HANDLE;
    free(g.shared_scratch);
    free(g.fi_scratch);
    g.shared_scratch = g.fi_scratch = nullptr;
    g.ready = 0;
}

bool make_interface(FfxInterface* iface, void** scratch, size_t contexts) {
    const size_t size = ffxGetScratchMemorySizeVK(g.physical, contexts);
    *scratch = calloc(1, size);
    if (!*scratch) return false;
    const FfxErrorCode e = ffxGetInterfaceVK(iface, ffxGetDeviceVK(&g.devctx), *scratch, size, contexts);
    if (e != FFX_OK) {
        say("ffxGetInterfaceVK failed (ffx %d)", (int)e);
        return false;
    }
    return true;
}


// --- FSR's binding names (v00.77: every pass read zeros and wrote nothing) ------------------------------------------
// The VK backend names each pipeline binding by converting the shader blob's UTF-8 name with
// std::wstring_convert<std::codecvt_utf8<wchar_t>> (ffx_vk.cpp ConvertUTF8ToUTF16). wchar_t is 16 bits on the PS5, but
// the payload SDK's libc++ converts to UCS-4 there (its __config sets _LIBCPP_SHORT_WCHAR for Windows and AIX only):
// each character lands as a 32-bit unit, so the 16-bit string reads 'r', 0, 'w', 0, ... and every name is cut to its
// first letter. The effects then find no resource for any binding (patchResourceBindings stops at the first unknown
// name; its result is not checked), the bindings keep resource 0 (the null resource), no descriptor is written, and
// every pass reads zeros and writes nowhere -- while the GPU still runs them (5.8 ms at 4K). Each pipeline's names are
// written again here from the blob (plain ASCII widening) right after the backend made it, before the effect matches
// them. PS5_FSR3_FG_NAMEFIX=0: left as the backend wrote them (reproduces the zeros).
FfxCreatePipelineFunc g_backend_create_pipeline;
int g_namefix = 1;

void widen(const char* in, wchar_t* out, size_t cap) {
    size_t i = 0;
    for (; in && in[i] && i + 1 < cap; i++) out[i] = (wchar_t)(unsigned char)in[i];
    for (; i < cap; i++) out[i] = 0;
}

int same_name(const wchar_t* a, const char* b) {
    size_t i = 0;
    for (; b[i]; i++)
        if (a[i] != (wchar_t)(unsigned char)b[i]) return 0;
    return a[i] == 0;
}

void narrow(const wchar_t* in, char* out, size_t cap) {
    size_t i = 0;
    for (; in && in[i] && i + 1 < cap; i++) out[i] = (unsigned)in[i] < 128u ? (char)in[i] : '?';
    out[i] = 0;
}

// One kind of binding, flattened as CreatePipelineVK flattens it. *seen: the backend's first name of a wrong one.
unsigned fix_kind(FfxResourceBinding* b, uint32_t n_out, uint32_t blob_count, const char** names, const uint32_t* counts,
                  const uint32_t* spaces, int skip_space1, char* seen, size_t seen_cap, const char** want) {
    unsigned fixed = 0, k = 0;
    for (uint32_t i = 0; i < blob_count; i++) {
        if (skip_space1 && spaces && spaces[i] == 1) continue;
        const uint32_t c = counts ? counts[i] : 1u;
        for (uint32_t a = 0; a < c && k < n_out; a++, k++) {
            if (!names || !names[i] || same_name(b[k].name, names[i])) continue;
            if (!seen[0]) {
                narrow(b[k].name, seen, seen_cap);
                *want = names[i];
            }
            if (g_namefix) widen(names[i], b[k].name, FFX_RESOURCE_NAME_SIZE);
            fixed++;
        }
    }
    return fixed;
}

// What this runtime's libc++ makes of a binding name (as the backend converts it) and whether wcscmp matches our
// widened name: one log line at init.
void check_name_conversion(void) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    std::wstring_convert<std::codecvt_utf8<wchar_t>, wchar_t> cv;
    const std::wstring w = cv.from_bytes("rw_output");
#pragma clang diagnostic pop
    wchar_t ours[16];
    widen("rw_output", ours, 16);
    say("binding names: libc++ makes '%s' of 'rw_output' (%u units of %u bytes, the first %04x %04x)%s; wcscmp on our "
        "widened name %s", same_name(w.c_str(), "rw_output") ? "rw_output" : "something else", (unsigned)w.size(),
        (unsigned)sizeof(wchar_t), w.size() > 0 ? (unsigned)w[0] : 0u, w.size() > 1 ? (unsigned)w[1] : 0u,
        same_name(w.c_str(), "rw_output") ? "" : ": the names are repaired after each pipeline is made",
        wcscmp(ours, L"rw_output") == 0 ? "matches" : "DOES NOT MATCH (the effects cannot bind anything)");
}

FfxErrorCode fix_names_CreatePipeline(FfxInterface* iface, FfxShaderBlob* blob, const FfxPipelineDescription* desc,
                                      FfxUInt32 effect, FfxPipelineState* out) {
    const FfxErrorCode e = g_backend_create_pipeline(iface, blob, desc, effect, out);
    char name[64] = "?";
    if (desc) narrow(desc->name, name, sizeof name);
    if (e != FFX_OK || !blob || !out) {
        say("pipeline %s: not made (ffx %d)", name, (int)e);
        return e;
    }
    char seen[64] = "";
    const char* want = "";
    unsigned fixed = 0;
    fixed += fix_kind(out->srvTextureBindings, out->srvTextureCount, blob->srvTextureCount, blob->boundSRVTextureNames,
                      blob->boundSRVTextureCounts, nullptr, 0, seen, sizeof seen, &want);
    fixed += fix_kind(out->uavTextureBindings, out->uavTextureCount, blob->uavTextureCount, blob->boundUAVTextureNames,
                      blob->boundUAVTextureCounts, nullptr, 0, seen, sizeof seen, &want);
    fixed += fix_kind(out->srvBufferBindings, out->srvBufferCount, blob->srvBufferCount, blob->boundSRVBufferNames,
                      blob->boundSRVBufferCounts, blob->boundSRVBufferSpaces, 1, seen, sizeof seen, &want);
    fixed += fix_kind(out->uavBufferBindings, out->uavBufferCount, blob->uavBufferCount, blob->boundUAVBufferNames,
                      blob->boundUAVBufferCounts, nullptr, 0, seen, sizeof seen, &want);
    for (uint32_t i = 0; i < out->constCount && i < blob->cbvCount; i++) {
        if (!blob->boundConstantBufferNames || !blob->boundConstantBufferNames[i] ||
            same_name(out->constantBufferBindings[i].name, blob->boundConstantBufferNames[i]))
            continue;
        if (!seen[0]) {
            narrow(out->constantBufferBindings[i].name, seen, sizeof seen);
            want = blob->boundConstantBufferNames[i];
        }
        if (g_namefix) widen(blob->boundConstantBufferNames[i], out->constantBufferBindings[i].name, FFX_RESOURCE_NAME_SIZE);
        fixed++;
    }
    static int caps_read;
    static FfxDeviceCapabilities caps;
    if (!caps_read) {
        memset(&caps, 0, sizeof caps);
        iface->fpGetDeviceCapabilities(iface, &caps);
        caps_read = 1;
    }
    const unsigned total = out->srvTextureCount + out->uavTextureCount + out->srvBufferCount + out->uavBufferCount + out->constCount;
    char wave[24];
    if (g_wave) snprintf(wave, sizeof wave, "wave%u asked", g_wave);
    else snprintf(wave, sizeof wave, "the driver's wave");
    // which shaders: FSR asks the 16-bit set when the device has FP16 and wave64 only from shader model 6.6 (never on
    // its VK backend); in this build the 16-bit and wave64 sets are the 32-bit SPIR-V (gen_ffx_spirv.py)
    if (fixed)
        say("pipeline %s: SPIR-V %u bytes (FP16 set %s, %s), %u bindings: %u names %s (the backend's '%s' for '%s')", name,
            blob->size, caps.fp16Supported ? "asked" : "not asked", wave, total, fixed,
            g_namefix ? "repaired" : "LEFT WRONG (PS5_FSR3_FG_NAMEFIX=0)", seen, want);
    else
        say("pipeline %s: SPIR-V %u bytes (FP16 set %s, %s), %u bindings, names right", name, blob->size,
            caps.fp16Supported ? "asked" : "not asked", wave, total);
    return e;
}

}  // namespace

// --- the Vulkan loader's global functions, for the VK backend (ffx_ps5_shim.h) ---------------------------------
extern "C" {
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL ffxps5_vkGetDeviceProcAddr(VkDevice device, const char* name) {
    if (!strcmp(name, "vkCreateDescriptorPool")) return reinterpret_cast<PFN_vkVoidFunction>(clamp_CreateDescriptorPool);
    if (!strcmp(name, "vkAllocateMemory")) return reinterpret_cast<PFN_vkVoidFunction>(count_AllocateMemory);
    if (!strcmp(name, "vkFreeMemory")) return reinterpret_cast<PFN_vkVoidFunction>(count_FreeMemory);
    // debug labels, object names, buffer markers: the backend checks for NULL; vkd3d's device may not have enabled
    // their extensions, so none of them is handed out
    if (strstr(name, "DebugUtils") || strstr(name, "BufferMarker")) return nullptr;
#define CHECKED(fn, var, wrap) \
    if (!strcmp(name, #fn)) { var = reinterpret_cast<decltype(var)>(g_gdpa(device, name)); return reinterpret_cast<PFN_vkVoidFunction>(wrap); }
    CHECKED(vkCreateImage, g_create_image, chk_CreateImage)
    CHECKED(vkCreateImageView, g_create_view, chk_CreateImageView)
    CHECKED(vkCreateBuffer, g_create_buffer, chk_CreateBuffer)
    CHECKED(vkCreateComputePipelines, g_create_pipes, chk_CreateComputePipelines)
    CHECKED(vkCreateDescriptorSetLayout, g_create_dsl, chk_CreateDescriptorSetLayout)
    CHECKED(vkCreatePipelineLayout, g_create_pl, chk_CreatePipelineLayout)
    CHECKED(vkAllocateDescriptorSets, g_alloc_sets, chk_AllocateDescriptorSets)
    CHECKED(vkCreateShaderModule, g_create_module, chk_CreateShaderModule)
#undef CHECKED
    return g_gdpa(device, name);
}
VKAPI_ATTR VkResult VKAPI_CALL ffxps5_vkEnumerateDeviceExtensionProperties(VkPhysicalDevice pd, const char* layer,
                                                                           uint32_t* count, VkExtensionProperties* props) {
    return instance_fn<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties")(pd, layer, count, props);
}
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice pd, VkPhysicalDeviceMemoryProperties* p) {
    instance_fn<PFN_vkGetPhysicalDeviceMemoryProperties>("vkGetPhysicalDeviceMemoryProperties")(pd, p);
}
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetPhysicalDeviceProperties(VkPhysicalDevice pd, VkPhysicalDeviceProperties* p) {
    instance_fn<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties")(pd, p);
}
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetPhysicalDeviceProperties2(VkPhysicalDevice pd, VkPhysicalDeviceProperties2* p) {
    PFN_vkGetPhysicalDeviceProperties2 f = instance_fn<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2");
    if (!f) f = instance_fn<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2KHR");
    f(pd, p);
    if (g_wave)   // PS5_FSR3_FG_WAVE: FSR told the device has only that subgroup size
        for (VkBaseOutStructure* x = static_cast<VkBaseOutStructure*>(p->pNext); x; x = x->pNext)
            if (x->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES) {
                VkPhysicalDeviceSubgroupSizeControlProperties* sc = reinterpret_cast<VkPhysicalDeviceSubgroupSizeControlProperties*>(x);
                sc->minSubgroupSize = sc->maxSubgroupSize = g_wave;
            }
}
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetPhysicalDeviceFeatures2(VkPhysicalDevice pd, VkPhysicalDeviceFeatures2* f2) {
    PFN_vkGetPhysicalDeviceFeatures2 f = instance_fn<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2");
    if (!f) f = instance_fn<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2KHR");
    f(pd, f2);
    if (g_fp16_off)   // PS5_FSR3_FG_FP16=0: FSR told the device has no FP16
        for (VkBaseOutStructure* x = static_cast<VkBaseOutStructure*>(f2->pNext); x; x = x->pNext)
            if (x->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES)
                reinterpret_cast<VkPhysicalDeviceShaderFloat16Int8Features*>(x)->shaderFloat16 = VK_FALSE;
}
VKAPI_ATTR VkResult VKAPI_CALL ffxps5_vkCreateImage(VkDevice d, const VkImageCreateInfo* i, const VkAllocationCallbacks* a, VkImage* o) {
    return device_fn<PFN_vkCreateImage>("vkCreateImage")(d, i, a, o);
}
VKAPI_ATTR void VKAPI_CALL ffxps5_vkDestroyImage(VkDevice d, VkImage o, const VkAllocationCallbacks* a) {
    device_fn<PFN_vkDestroyImage>("vkDestroyImage")(d, o, a);
}
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetImageMemoryRequirements(VkDevice d, VkImage o, VkMemoryRequirements* r) {
    device_fn<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(d, o, r);
}
VKAPI_ATTR VkResult VKAPI_CALL ffxps5_vkCreateBuffer(VkDevice d, const VkBufferCreateInfo* i, const VkAllocationCallbacks* a, VkBuffer* o) {
    return device_fn<PFN_vkCreateBuffer>("vkCreateBuffer")(d, i, a, o);
}
VKAPI_ATTR void VKAPI_CALL ffxps5_vkDestroyBuffer(VkDevice d, VkBuffer o, const VkAllocationCallbacks* a) {
    device_fn<PFN_vkDestroyBuffer>("vkDestroyBuffer")(d, o, a);
}
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetBufferMemoryRequirements(VkDevice d, VkBuffer o, VkMemoryRequirements* r) {
    device_fn<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(d, o, r);
}
VKAPI_ATTR VkResult VKAPI_CALL ffxps5_vkAllocateMemory(VkDevice d, const VkMemoryAllocateInfo* i, const VkAllocationCallbacks* a,
                                                      VkDeviceMemory* o) {
    return count_AllocateMemory(d, i, a, o);
}

// --- what AMD's ffx_message.cpp and ffx_assert.cpp provide (they include <windows.h>): messages to our log ----------
static ffxMessageCallback s_msg_cb;
FFX_API void ffxSetPrintMessageCallback(ffxMessageCallback callback, uint32_t debugLevel) {
    (void)debugLevel;
    s_msg_cb = callback;
}
FFX_API void ffxPrintMessage(uint32_t type, const wchar_t* message) {
    if (s_msg_cb) {
        s_msg_cb(type, message);
        return;
    }
    char line[300];
    size_t i = 0;
    for (; message && message[i] && i < sizeof line - 1; i++) line[i] = (char)(message[i] < 128 ? message[i] : '?');
    line[i] = 0;
    say("FSR message (%u): %s", type, line);
}
FFX_API bool ffxAssertReport(const char* file, int32_t line, const char* condition, const char* msg) {
    say("FSR assertion %s:%d: %s %s", file ? file : "?", (int)line, condition ? condition : "", msg ? msg : "");
    return false;
}
FFX_API void ffxAssertSetPrintingCallback(FfxAssertCallback callback) { (void)callback; }
}  // extern "C"

// --- ffx_backends.h's two (the GPU memory queries of the effects) ------------------------------------------------
FfxErrorCode GetResourceSizeFromDescription(FfxDevice device, const FfxCreateResourceDescription* d, uint64_t* size,
                                            uint64_t* alignment) {
    return ffxGetResourceSizeFromDescriptionVK(device, d, size, alignment);
}
FfxErrorCode GetBackendContextGpuMemoryUsage(FfxDevice device, size_t contexts, uint64_t* bytes) {
    return ffxGetBackendContextGpuMemoryUsageVK(device, contexts, bytes);
}

// --- the API --------------------------------------------------------------------------------------------------
// v00.92: frame generation's and anti-aliasing's contexts are made on two threads (the swap chain's pacing thread,
// the renderer's): one at a time, and the device both use set up by whichever comes first (the same device).
static pthread_mutex_t g_init_mu = PTHREAD_MUTEX_INITIALIZER;

static bool device_setup(VkInstance instance, VkPhysicalDevice physical, VkDevice device, PFN_vkGetInstanceProcAddr gipa,
                         void (*log_fn)(const char* line)) {
    if (!g_log) g_log = log_fn;
    if (g_gdpa && g_device == device) return true;
    g_instance = instance;
    g_gipa = gipa;
    g_device = device;
    g_gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(instance, "vkGetDeviceProcAddr"));
    if (!g_gdpa) {
        say("no vkGetDeviceProcAddr");
        return false;
    }
    g_create_pool = device_fn<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool");
    g_alloc = device_fn<PFN_vkAllocateMemory>("vkAllocateMemory");
    g_free = device_fn<PFN_vkFreeMemory>("vkFreeMemory");
    g.physical = physical;
    g.devctx.vkDevice = device;
    g.devctx.vkPhysicalDevice = physical;
    g.devctx.vkDeviceProcAddr = ffxps5_vkGetDeviceProcAddr;
    return true;
}

static int fg_init_locked(VkInstance instance, VkPhysicalDevice physical, VkDevice device, PFN_vkGetInstanceProcAddr gipa,
                          unsigned w, unsigned h, void (*log_fn)(const char* line)) {
    if (g.ready) return 1;
    if (!device_setup(instance, physical, device, gipa, log_fn)) return 0;
    g.w = w;
    g.h = h;
    const unsigned long long mem0 = g_mem_bytes;

    // as the SDK's provider: one backend for the shared resources, one (two contexts) for optical flow + interpolation
    g_fp16_off = env_long("PS5_FSR3_FG_FP16", 1) == 0;
    g_wave = (uint32_t)env_long("PS5_FSR3_FG_WAVE", 0);
    if (g_wave != 32u && g_wave != 64u) g_wave = 0;
    g_namefix = env_long("PS5_FSR3_FG_NAMEFIX", 1) != 0;
    if (g_fp16_off || g_wave || !g_namefix)
        say("switches: FP16 %s, wave %s, binding names %s", g_fp16_off ? "hidden from FSR (PS5_FSR3_FG_FP16=0)" : "as the device",
            g_wave == 32u ? "32 required" : g_wave == 64u ? "64 required" : "the driver's",
            g_namefix ? "repaired" : "left as the backend wrote them (PS5_FSR3_FG_NAMEFIX=0)");
    if (!make_interface(&g.shared_if, &g.shared_scratch, 1) || !make_interface(&g.fi_if, &g.fi_scratch, 2)) {
        release_all();
        return 0;
    }
    check_name_conversion();
    g_backend_create_pipeline = g.fi_if.fpCreatePipeline;   // the effects make their pipelines through this
    g.fi_if.fpCreatePipeline = fix_names_CreatePipeline;
    FfxErrorCode e = g.shared_if.fpCreateBackendContext(&g.shared_if, FFX_EFFECT_SHAREDAPIBACKEND, nullptr, &g.shared_ctx);
    if (e != FFX_OK) {
        say("shared backend context not made (ffx %d)", (int)e);
        release_all();
        return 0;
    }
    g.have_shared_ctx = 1;

    FfxOpticalflowContextDescription od;
    memset(&od, 0, sizeof od);
    od.backendInterface = g.fi_if;
    od.resolution.width = w;
    od.resolution.height = h;
    if ((e = ffxOpticalflowContextCreate(&g_of, &od)) != FFX_OK) {
        say("optical flow context not made (ffx %d)", (int)e);
        release_all();
        return 0;
    }
    g.have_of = 1;

    FfxFrameInterpolationContextDescription fd;
    memset(&fd, 0, sizeof fd);
    fd.backendInterface = g.fi_if;
    fd.flags = FFX_FRAMEINTERPOLATION_ENABLE_DISPLAY_RESOLUTION_MOTION_VECTORS;   // depth and motion at the frame's size
    fd.maxRenderSize.width = w;
    fd.maxRenderSize.height = h;
    fd.displaySize.width = w;
    fd.displaySize.height = h;
    fd.backBufferFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    fd.previousInterpolationSourceFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    if ((e = ffxFrameInterpolationContextCreate(&g_fi, &fd)) != FFX_OK) {
        say("frame interpolation context not made (ffx %d)", (int)e);
        release_all();
        return 0;
    }
    g.have_fi = 1;

    FfxOpticalflowSharedResourceDescriptions ofr;
    FfxFrameInterpolationSharedResourceDescriptions fir;
    memset(&ofr, 0, sizeof ofr);
    memset(&fir, 0, sizeof fir);
    bool ok = ffxOpticalflowGetSharedResourceDescriptions(&g_of, &ofr) == FFX_OK &&
              ffxFrameInterpolationGetSharedResourceDescriptions(&g_fi, &fir) == FFX_OK;
    ok = ok && make_shared(SH_OF_VECTOR, &ofr.opticalFlowVector, nullptr) &&
         make_shared(SH_OF_SCD, &ofr.opticalFlowSCD, nullptr);
    static const wchar_t* const names[6] = {L"FI_DilatedDepth0", L"FI_DilatedDepth1", L"FI_DilatedMotionVectors0",
                                            L"FI_DilatedMotionVectors1", L"FI_ReconstructedPrevDepth0",
                                            L"FI_ReconstructedPrevDepth1"};
    for (int i = 0; i < 2 && ok; i++)
        ok = make_shared(SH_DILATED_DEPTH + i, &fir.dilatedDepth, names[i]) &&
             make_shared(SH_DILATED_MV + i, &fir.dilatedMotionVectors, names[2 + i]) &&
             make_shared(SH_RECON_DEPTH + i, &fir.reconstructedPrevNearestDepth, names[4 + i]);
    if (!ok || !make_output()) {
        say("frame generation resources not made");
        release_all();
        return 0;
    }
    fn.barrier = device_fn<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    fn.bind_pipe = device_fn<PFN_vkCmdBindPipeline>("vkCmdBindPipeline");
    fn.bind_sets = device_fn<PFN_vkCmdBindDescriptorSets>("vkCmdBindDescriptorSets");
    fn.dispatch = device_fn<PFN_vkCmdDispatch>("vkCmdDispatch");
    fn.copy_to_buffer = device_fn<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer");
    fn.invalidate = device_fn<PFN_vkInvalidateMappedMemoryRanges>("vkInvalidateMappedMemoryRanges");
    g_alpha.on = env_long("PS5_FSR3_FG_ALPHA", 1) != 0;
    if (g_alpha.on && !make_alpha()) {
        say("the alpha pass could not be made: generated frames keep FSR's alpha 0 (black on the PS5)");
        free_alpha();
    } else if (!g_alpha.on) {
        say("PS5_FSR3_FG_ALPHA=0: generated frames keep the alpha FSR wrote (0 on RDNA: black on the PS5), a test");
    }
    {   // what FSR chose its shaders by (its VK backend says shader model 5.1: no wave64 permutations)
        FfxDeviceCapabilities caps;
        memset(&caps, 0, sizeof caps);
        g.fi_if.fpGetDeviceCapabilities(&g.fi_if, &caps);
        const unsigned sm = (unsigned)caps.maximumSupportedShaderModel;   // FFX_SHADER_MODEL_5_1 = 0, 6_0 = 1, ...
        say("device for FSR: waves of %u to %u lanes, FP16 %s, shader model %s%u (wave64 shaders %s)", caps.waveLaneCountMin,
            caps.waveLaneCountMax, caps.fp16Supported ? "yes" : "no", sm ? "6." : "5.", sm ? sm - 1u : 1u,
            sm >= (unsigned)FFX_SHADER_MODEL_6_6 ? "possible" : "not used");
    }
    g.dispatches = 0;
    diag_init();
    g.toggle = 0;
    g.out_ready = 0;
    g.ready = 1;
    say("FSR 3 frame interpolation %d.%d.%d + optical flow ready: %ux%u, %.1f MiB of GPU memory", FFX_FRAMEINTERPOLATION_VERSION_MAJOR,
        FFX_FRAMEINTERPOLATION_VERSION_MINOR, FFX_FRAMEINTERPOLATION_VERSION_PATCH, w, h,
        (double)(g_mem_bytes - mem0) / (1024.0 * 1024.0));
    return 1;
}

extern "C" int ps5_fg_init(VkInstance instance, VkPhysicalDevice physical, VkDevice device, PFN_vkGetInstanceProcAddr gipa,
                           unsigned w, unsigned h, void (*log_fn)(const char* line)) {
    pthread_mutex_lock(&g_init_mu);
    const int r = fg_init_locked(instance, physical, device, gipa, w, h, log_fn);
    pthread_mutex_unlock(&g_init_mu);
    return r;
}

// AMD's frame interpolation for the generated frame at f->t between the previous real frame and this one (color), on
// the depth and motion this real frame's prepare left in the toggle's shared resources, into g.out (alpha pass after).
static int record_interpolation(VkCommandBuffer cmd, FfxCommandList list, const ps5_fg_frame* f, const FfxApiResource& color,
                                int t, VkImage* out) {
    FfxFrameInterpolationDispatchDescription d;
    memset(&d, 0, sizeof d);
    d.flags = ((f->flags & PS5_FG_DEBUG_VIEW) ? FFX_FRAMEINTERPOLATION_DISPATCH_DRAW_DEBUG_VIEW : 0u) |
              ((f->flags & PS5_FG_TEAR_LINES) ? FFX_FRAMEINTERPOLATION_DISPATCH_DRAW_DEBUG_TEAR_LINES : 0u) |
              ((f->flags & PS5_FG_RESET_MARKS) ? FFX_FRAMEINTERPOLATION_DISPATCH_DRAW_DEBUG_RESET_INDICATORS : 0u) |
              (f->more ? FFX_FRAMEINTERPOLATION_DISPATCH_KEEP_PREVIOUS_SOURCE : 0u);   // history kept for the next one
    d.commandList = list;
    d.displaySize.width = g.w;
    d.displaySize.height = g.h;
    d.renderSize.width = g.w;
    d.renderSize.height = g.h;
    d.currentBackBuffer = color;
    d.output = image_res(g.out, FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM, g.w, g.h, FFX_API_RESOURCE_USAGE_UAV,
                         FFX_API_RESOURCE_STATE_COPY_SRC);
    d.interpolationRect.left = 0;
    d.interpolationRect.top = 0;
    d.interpolationRect.width = (int32_t)g.w;
    d.interpolationRect.height = (int32_t)g.h;
    d.opticalFlowVector = shared_res(SH_OF_VECTOR);
    d.opticalFlowSceneChangeDetection = shared_res(SH_OF_SCD);
    d.opticalFlowBufferSize.width = (g.w + 7) / 8;
    d.opticalFlowBufferSize.height = (g.h + 7) / 8;
    d.opticalFlowScale.x = 1.0f / (float)g.w;
    d.opticalFlowScale.y = 1.0f / (float)g.h;
    d.opticalFlowBlockSize = 8;
    d.cameraNear = f->cam_near;
    d.cameraFar = f->cam_far;
    d.cameraFovAngleVertical = f->fovy;
    d.viewSpaceToMetersFactor = 1.0f;
    d.frameTimeDelta = f->dt_ms;
    d.reset = f->reset != 0;
    d.backBufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
    d.minMaxLuminance[0] = 0.0f;
    d.minMaxLuminance[1] = 1.0f;
    d.frameID = f->frame_id;
    d.dilatedDepth = shared_res(SH_DILATED_DEPTH + t);   // what this real frame's prepare wrote
    d.dilatedMotionVectors = shared_res(SH_DILATED_MV + t);
    d.reconstructedPrevDepth = shared_res(SH_RECON_DEPTH + t);
    d.interpolationT = f->t;   // 0: halfway
    const FfxErrorCode e = ffxFrameInterpolationDispatch(&g_fi, &d);
    if (e != FFX_OK) {
        say("interpolation failed (ffx %d)", (int)e);
        return 0;
    }
    g.dispatches++;
    after_dispatch(cmd, f, t);   // the alpha pass (and the self-test's and a capture's copies)
    *out = g.out;
    return 1;
}

extern "C" int ps5_fg_record(VkCommandBuffer cmd, const ps5_fg_frame* f, VkImage* out) {
    if (!g.ready || f->width != g.w || f->height != g.h) return 0;
    const FfxCommandList list = ffxGetCommandListVK(cmd);
    if (!g.out_ready) {   // our output's first use: cleared to opaque black (what shows if FSR writes nothing; the
                          // memory's old contents otherwise), then in TRANSFER_SRC_OPTIMAL (FSR returns it there)
        image_barrier(cmd, g.out, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                      0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkClearColorValue black;
        memset(&black, 0, sizeof black);
        black.float32[3] = 1.0f;
        VkImageSubresourceRange range;
        memset(&range, 0, sizeof range);
        range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        range.levelCount = 1;
        range.layerCount = 1;
        device_fn<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(cmd, g.out, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1,
                                                                    &range);
        image_barrier(cmd, g.out, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                      VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        g.out_ready = 1;
    }
    g.toggle ^= 1u;
    const int t = (int)g.toggle;
    const FfxApiResource color = image_res(f->color, FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM, g.w, g.h,
                                           FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COPY_SRC);

    FfxFrameInterpolationPrepareDescription p;
    memset(&p, 0, sizeof p);
    p.commandList = list;
    p.renderSize.width = g.w;
    p.renderSize.height = g.h;
    p.motionVectorScale.x = 1.0f;   // pixels (the motion target's size is the display size)
    p.motionVectorScale.y = 1.0f;
    p.frameTimeDelta = f->dt_ms;
    p.cameraNear = f->cam_near;
    p.cameraFar = f->cam_far;
    p.viewSpaceToMetersFactor = 1.0f;
    p.cameraFovAngleVertical = f->fovy;
    p.depth = image_res(f->depth, FFX_API_SURFACE_FORMAT_R32_FLOAT, g.w, g.h, FFX_API_RESOURCE_USAGE_READ_ONLY,
                        FFX_API_RESOURCE_STATE_COMPUTE_READ);
    p.motionVectors = image_res(f->motion, FFX_API_SURFACE_FORMAT_R16G16_FLOAT, g.w, g.h, FFX_API_RESOURCE_USAGE_READ_ONLY,
                                FFX_API_RESOURCE_STATE_COMPUTE_READ);
    p.frameID = f->frame_id;
    p.dilatedDepth = shared_res(SH_DILATED_DEPTH + t);
    p.dilatedMotionVectors = shared_res(SH_DILATED_MV + t);
    p.reconstructedPrevDepth = shared_res(SH_RECON_DEPTH + t);
    for (int k = 0; k < 3; k++) {   // (FfxFloat32x3 is float[3])
        p.cameraPosition[k] = f->cam_pos[k];
        p.cameraUp[k] = f->cam_up[k];
        p.cameraRight[k] = f->cam_right[k];
        p.cameraForward[k] = f->cam_fwd[k];
    }
    FfxErrorCode e = ffxFrameInterpolationPrepare(&g_fi, &p);
    if (e != FFX_OK) {
        say("prepare failed (ffx %d)", (int)e);
        return 0;
    }

    FfxOpticalflowDispatchDescription o;
    memset(&o, 0, sizeof o);
    o.commandList = list;
    o.color = color;
    o.opticalFlowVector = shared_res(SH_OF_VECTOR);
    o.opticalFlowSCD = shared_res(SH_OF_SCD);
    o.reset = f->reset != 0;
    o.backbufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
    o.minMaxLuminance.x = 0.0f;
    o.minMaxLuminance.y = 1.0f;
    if ((e = ffxOpticalflowContextDispatch(&g_of, &o)) != FFX_OK) {
        say("optical flow failed (ffx %d)", (int)e);
        return 0;
    }

    return record_interpolation(cmd, list, f, color, t, out);
}

extern "C" int ps5_fg_record_more(VkCommandBuffer cmd, const ps5_fg_frame* f, VkImage* out) {
    if (!g.ready || !g.out_ready || f->width != g.w || f->height != g.h) return 0;
    const FfxApiResource color = image_res(f->color, FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM, g.w, g.h,
                                           FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COPY_SRC);
    return record_interpolation(cmd, ffxGetCommandListVK(cmd), f, color, (int)g.toggle, out);   // the same toggle
}

extern "C" void ps5_fg_collect(unsigned slot) {
    if (!g.ready) return;
    if (g_st.pending && g_st.slot == slot) selftest_report();
    if (g_shot.state.load() == 1 && g_shot.slot == slot) g_shot.state.store(2);   // its thread writes the files
}

extern "C" unsigned long long ps5_fg_memory(void) { return g.ready ? g_mem_bytes : 0; }

extern "C" void ps5_fg_shutdown(void) {
    pthread_mutex_lock(&g_init_mu);
    if (g.ready || g.have_shared_ctx) release_all();
    pthread_mutex_unlock(&g_init_mu);
}

// --- v00.92: FSR 3's upscaler at the render size: anti-aliasing (PS5 port) ------------------------------------------
// AMD's FSR 3.1 upscaler (FidelityFX SDK 2.4.0, MIT: upscalers/fsr3, vendored beside frame interpolation; its SPIR-V
// from ps5/gen_ffx_spirv.py) with the render size equal to the output size: nothing enlarged, its temporal
// accumulation used as anti-aliasing (AMD's "native AA"). The renderer moves the scene by a sub-pixel Halton(2,3)
// offset each frame (rsx_fsr3_ps5.h fsr3_jitter_for_draw), copies it into our colour image and calls SetMarker on its
// own command list right before the present pass; vkd3d hands us that list's command buffer there
// (vkd3d_gowa_set_external_record; ps5_d3d12.c aa_marker), so AMD's passes run in the frame's order, on the depth
// and motion the renderer made for frame generation (the camera's motion, and moving objects' own from the game's
// motion-blur velocity draws when FSR3_OBJECTS is on). Its own interfaces and contexts (frame generation's untouched):
// one backend for the three shared resources the upscaler writes, one for the upscaler.
namespace {
enum { AA_DILATED_DEPTH, AA_DILATED_MV, AA_RECON_DEPTH, AA_SHARED };
struct AaState {
    int ready;
    unsigned w, h;
    FfxInterface shared_if, up_if;
    void* shared_scratch;
    void* up_scratch;
    uint32_t shared_ctx;
    int have_shared_ctx, have_up;
    FfxResourceInternal shared[AA_SHARED];
    int have_res[AA_SHARED];
    unsigned long long dispatches, fails, mem;
};
AaState g_aa;
FfxFsr3UpscalerContext g_up;   // AMD's opaque context

void aa_release(void) {
    for (int i = 0; i < AA_SHARED; i++)
        if (g_aa.have_res[i]) {
            g_aa.shared_if.fpDestroyResource(&g_aa.shared_if, g_aa.shared[i], g_aa.shared_ctx);
            g_aa.have_res[i] = 0;
        }
    if (g_aa.have_up) ffxFsr3UpscalerContextDestroy(&g_up);
    if (g_aa.have_shared_ctx) g_aa.shared_if.fpDestroyBackendContext(&g_aa.shared_if, g_aa.shared_ctx);
    g_aa.have_up = g_aa.have_shared_ctx = 0;
    free(g_aa.shared_scratch);
    free(g_aa.up_scratch);
    g_aa.shared_scratch = g_aa.up_scratch = nullptr;
    g_aa.ready = 0;
}

FfxApiResource aa_shared_res(int i) { return g_aa.shared_if.fpGetResource(&g_aa.shared_if, g_aa.shared[i]); }

// PS5_FSR3_AA_CHECK=1: AMD's checks of the dispatch's values, and their messages in the log
void aa_message(FfxApiMsgType type, const wchar_t* message) {
    char line[300];
    size_t i = 0;
    for (; message && message[i] && i < sizeof line - 1; i++) line[i] = (unsigned)message[i] < 128u ? (char)message[i] : '?';
    line[i] = 0;
    say("aa: FSR message (%u): %s", (unsigned)type, line);
}

int aa_init_locked(unsigned w, unsigned h) {
    const unsigned long long mem0 = g_mem_bytes;
    if (!make_interface(&g_aa.shared_if, &g_aa.shared_scratch, 1) ||
        !make_interface(&g_aa.up_if, &g_aa.up_scratch, FFX_FSR3UPSCALER_CONTEXT_COUNT)) {
        aa_release();
        return 0;
    }
    if (!g_backend_create_pipeline) g_backend_create_pipeline = g_aa.up_if.fpCreatePipeline;   // (all VK interfaces': one)
    g_aa.up_if.fpCreatePipeline = fix_names_CreatePipeline;   // the binding-name repair (v00.77), as frame generation's
    FfxErrorCode e = g_aa.shared_if.fpCreateBackendContext(&g_aa.shared_if, FFX_EFFECT_SHAREDAPIBACKEND, nullptr, &g_aa.shared_ctx);
    if (e != FFX_OK) {
        say("aa: shared backend context not made (ffx %d)", (int)e);
        aa_release();
        return 0;
    }
    g_aa.have_shared_ctx = 1;
    FfxFsr3UpscalerContextDescription d;
    memset(&d, 0, sizeof d);
    // depth and motion at the output's size (= the render size); depth 0 near, not infinite; the colour is SDR (the
    // back buffer's) and its exposure FSR's own
    d.flags = FFX_FSR3UPSCALER_ENABLE_DISPLAY_RESOLUTION_MOTION_VECTORS | FFX_FSR3UPSCALER_ENABLE_AUTO_EXPOSURE;
    if (env_long("PS5_FSR3_AA_CHECK", 0)) {
        d.flags |= FFX_FSR3UPSCALER_ENABLE_DEBUG_CHECKING;
        d.fpMessage = aa_message;
    }
    d.maxRenderSize.width = w;
    d.maxRenderSize.height = h;
    d.maxUpscaleSize.width = w;
    d.maxUpscaleSize.height = h;
    d.backendInterface = g_aa.up_if;
    if ((e = ffxFsr3UpscalerContextCreate(&g_up, &d)) != FFX_OK) {
        say("aa: FSR 3 upscaler context not made (ffx %d)", (int)e);
        aa_release();
        return 0;
    }
    g_aa.have_up = 1;
    FfxFsr3UpscalerSharedResourceDescriptions sr;
    memset(&sr, 0, sizeof sr);
    if ((e = ffxFsr3UpscalerGetSharedResourceDescriptions(&g_up, &sr)) != FFX_OK) {
        say("aa: shared resource descriptions not given (ffx %d)", (int)e);
        aa_release();
        return 0;
    }
    const FfxCreateResourceDescription* descs[AA_SHARED] = {&sr.dilatedDepth, &sr.dilatedMotionVectors,
                                                            &sr.reconstructedPrevNearestDepth};
    static const wchar_t* const names[AA_SHARED] = {L"AA_DilatedDepth", L"AA_DilatedMotionVectors", L"AA_ReconstructedPrevNearestDepth"};
    for (int i = 0; i < AA_SHARED; i++) {
        FfxCreateResourceDescription c = *descs[i];
        c.name = names[i];
        if ((e = g_aa.shared_if.fpCreateResource(&g_aa.shared_if, &c, g_aa.shared_ctx, &g_aa.shared[i])) != FFX_OK) {
            say("aa: shared resource %d not made (ffx %d)", i, (int)e);
            aa_release();
            return 0;
        }
        g_aa.have_res[i] = 1;
    }
    g_aa.w = w;
    g_aa.h = h;
    g_aa.dispatches = g_aa.fails = 0;
    g_aa.mem = g_mem_bytes - mem0;
    g_aa.ready = 1;
    say("aa: FSR 3 upscaler %d.%d.%d ready as anti-aliasing: %ux%u in and out, %d jitter phases, %.1f MiB of GPU memory",
        FFX_FSR3UPSCALER_VERSION_MAJOR, FFX_FSR3UPSCALER_VERSION_MINOR, FFX_FSR3UPSCALER_VERSION_PATCH, w, h,
        (int)ffxFsr3UpscalerGetJitterPhaseCount((int32_t)w, (int32_t)w), (double)g_aa.mem / (1024.0 * 1024.0));
    return 1;
}
}  // namespace

extern "C" int ps5_aa_init(VkInstance instance, VkPhysicalDevice physical, VkDevice device, PFN_vkGetInstanceProcAddr gipa,
                           unsigned w, unsigned h, void (*log_fn)(const char* line)) {
    pthread_mutex_lock(&g_init_mu);
    int r = g_aa.ready && g_aa.w == w && g_aa.h == h;
    if (!r && device_setup(instance, physical, device, gipa, log_fn)) {
        if (g_aa.ready || g_aa.have_shared_ctx || g_aa.shared_scratch) aa_release();   // another size (the GPU idle)
        r = aa_init_locked(w, h);
    }
    pthread_mutex_unlock(&g_init_mu);
    return r;
}

extern "C" int ps5_aa_record(VkCommandBuffer cmd, const ps5_aa_frame* f) {
    if (!g_aa.ready || f->width != g_aa.w || f->height != g_aa.h) return 0;
    const unsigned w = g_aa.w, h = g_aa.h;
    FfxFsr3UpscalerDispatchDescription u;
    memset(&u, 0, sizeof u);
    u.commandList = ffxGetCommandListVK(cmd);
    u.color = image_res(f->color, FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM, w, h, FFX_API_RESOURCE_USAGE_READ_ONLY,
                        FFX_API_RESOURCE_STATE_COMPUTE_READ);
    u.depth = image_res(f->depth, FFX_API_SURFACE_FORMAT_R32_FLOAT, w, h, FFX_API_RESOURCE_USAGE_READ_ONLY,
                        FFX_API_RESOURCE_STATE_COMPUTE_READ);
    u.motionVectors = image_res(f->motion, FFX_API_SURFACE_FORMAT_R16G16_FLOAT, w, h, FFX_API_RESOURCE_USAGE_READ_ONLY,
                                FFX_API_RESOURCE_STATE_COMPUTE_READ);
    u.output = image_res(f->output, FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM, w, h, FFX_API_RESOURCE_USAGE_UAV,
                         FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    // exposure, reactive and transparency masks: none (FSR's auto exposure; its own reactivity)
    u.dilatedDepth = aa_shared_res(AA_DILATED_DEPTH);
    u.dilatedMotionVectors = aa_shared_res(AA_DILATED_MV);
    u.reconstructedPrevNearestDepth = aa_shared_res(AA_RECON_DEPTH);
    u.jitterOffset.x = f->jitter_x;
    u.jitterOffset.y = f->jitter_y;
    u.motionVectorScale.x = 1.0f;   // pixels at the output's size
    u.motionVectorScale.y = 1.0f;
    u.renderSize.width = w;
    u.renderSize.height = h;
    u.upscaleSize.width = w;
    u.upscaleSize.height = h;
    u.enableSharpening = f->sharpness > 0.0f;
    u.sharpness = f->sharpness > 1.0f ? 1.0f : f->sharpness;
    u.frameTimeDelta = f->dt_ms;
    u.preExposure = 1.0f;
    u.reset = f->reset != 0;
    u.cameraNear = f->cam_near;
    u.cameraFar = f->cam_far;
    u.cameraFovAngleVertical = f->fovy;
    u.viewSpaceToMetersFactor = 1.0f;
    u.flags = (f->flags & 1u) ? FFX_FSR3UPSCALER_DISPATCH_DRAW_DEBUG_VIEW : 0u;
    const FfxErrorCode e = ffxFsr3UpscalerContextDispatch(&g_up, &u);
    if (e != FFX_OK) {
        if (g_aa.fails++ < 8) say("aa: FSR 3 upscaler dispatch failed (ffx %d)", (int)e);
        return 0;
    }
    if (!g_aa.dispatches++)
        say("aa: first anti-aliased frame recorded (%ux%u, jitter %+.3f %+.3f px, reset %d)", w, h, f->jitter_x, f->jitter_y,
            f->reset);
    return 1;
}

extern "C" void ps5_aa_shutdown(void) {
    pthread_mutex_lock(&g_init_mu);
    if (g_aa.ready || g_aa.have_shared_ctx || g_aa.shared_scratch) aa_release();
    pthread_mutex_unlock(&g_init_mu);
}
