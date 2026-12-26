/* AMD FidelityFX SDK 2.4.0 sources on the PS5 (x86_64-sie-ps5, clang, the payload SDK's libc and libc++): what
 * the SDK's code takes from MSVC's runtime and the Vulkan loader, forced into every FFX translation unit with
 * -include. Our own file (no AMD code); the FFX sources are compiled unmodified.
 *
 *   - MSVC's bounds-checked string functions (wcscpy_s, sprintf_s, ...), _countof, OutputDebugString
 *   - the loader's global vk* functions the VK backend calls directly (there is no loader on the PS5: RADV is linked
 *     into the title): renamed to ffxps5_vk*, which call RADV through the instance and device the frame-generation
 *     glue (ps5/gpu/ps5_fg.cpp) registers.
 *   - <miniz.h>: compressed shader blobs are never used (ours are plain SPIR-V), the decompressor is a stub. */
#pragma once
#ifndef FFX_PS5_SHIM_H
#define FFX_PS5_SHIM_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <wchar.h>
#include <stdlib.h>

#ifdef __cplusplus
template <typename T, size_t N> constexpr size_t ffxps5_countof(T (&)[N]) { return N; }
#define _countof(a) ffxps5_countof(a)
#else
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#endif

#ifndef UNREFERENCED_PARAMETER
#define UNREFERENCED_PARAMETER(x) ((void)(x))
#endif

#ifndef _TRUNCATE
#define _TRUNCATE ((size_t)-1)
#endif

#ifdef __cplusplus
static inline int wcscpy_s(wchar_t* dst, size_t n, const wchar_t* src)
{
    if (!dst || !n) return 22;
    size_t i = 0;
    if (src) for (; i + 1 < n && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
    return 0;
}
template <size_t N> static inline int wcscpy_s(wchar_t (&dst)[N], const wchar_t* src) { return wcscpy_s(dst, N, src); }
static inline int strcpy_s(char* dst, size_t n, const char* src)
{
    if (!dst || !n) return 22;
    size_t i = 0;
    if (src) for (; i + 1 < n && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
    return 0;
}
template <size_t N> static inline int strcpy_s(char (&dst)[N], const char* src) { return strcpy_s(dst, N, src); }
static inline int strncpy_s(char* dst, size_t n, const char* src, size_t count)
{
    if (!dst || !n) return 22;
    size_t i = 0;
    if (src) for (; i + 1 < n && i < count && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
    return 0;
}
static inline int sprintf_s(char* dst, size_t n, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    const int r = vsnprintf(dst, n, fmt, ap);
    va_end(ap);
    return r;
}
template <size_t N> static inline int sprintf_s(char (&dst)[N], const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    const int r = vsnprintf(dst, N, fmt, ap);
    va_end(ap);
    return r;
}
static inline int swprintf_s(wchar_t* dst, size_t n, const wchar_t* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    const int r = vswprintf(dst, n, fmt, ap);
    va_end(ap);
    return r;
}
static inline int wcstombs_s(size_t* ret, char* dst, size_t n, const wchar_t* src, size_t count)
{
    size_t i = 0;
    if (dst && n) {
        for (; i + 1 < n && i < count && src && src[i]; i++) dst[i] = (char)(src[i] < 128 ? src[i] : '?');
        dst[i] = 0;
    }
    if (ret) *ret = i + 1;
    return 0;
}
/* ffx_provider.h (reached through ffx_backends.h) names the driver-provider class, which the SDK's source drop does
 * not define; built without FFX_BACKEND_VK/DX12, nothing of it is used */
struct ffxProviderExternal;
static inline void OutputDebugStringA(const char* s) { if (s) fputs(s, stderr); }
static inline void OutputDebugStringW(const wchar_t* s) { if (s) fprintf(stderr, "%ls", s); }
#endif /* __cplusplus */

/* The Vulkan loader's global entry points the VK backend calls (see ps5_fg.cpp) */
#if defined(FFXPS5_VK_RENAME)
#include <vulkan/vulkan.h>
#ifdef __cplusplus
extern "C" {
#endif
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL ffxps5_vkGetDeviceProcAddr(VkDevice device, const char* name);
VKAPI_ATTR VkResult VKAPI_CALL ffxps5_vkEnumerateDeviceExtensionProperties(VkPhysicalDevice pd, const char* layer,
                                                                           uint32_t* count, VkExtensionProperties* props);
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice pd, VkPhysicalDeviceMemoryProperties* p);
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetPhysicalDeviceProperties(VkPhysicalDevice pd, VkPhysicalDeviceProperties* p);
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetPhysicalDeviceProperties2(VkPhysicalDevice pd, VkPhysicalDeviceProperties2* p);
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetPhysicalDeviceFeatures2(VkPhysicalDevice pd, VkPhysicalDeviceFeatures2* f);
VKAPI_ATTR VkResult VKAPI_CALL ffxps5_vkCreateImage(VkDevice d, const VkImageCreateInfo* i, const VkAllocationCallbacks* a, VkImage* o);
VKAPI_ATTR void VKAPI_CALL ffxps5_vkDestroyImage(VkDevice d, VkImage o, const VkAllocationCallbacks* a);
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetImageMemoryRequirements(VkDevice d, VkImage o, VkMemoryRequirements* r);
VKAPI_ATTR VkResult VKAPI_CALL ffxps5_vkCreateBuffer(VkDevice d, const VkBufferCreateInfo* i, const VkAllocationCallbacks* a, VkBuffer* o);
VKAPI_ATTR void VKAPI_CALL ffxps5_vkDestroyBuffer(VkDevice d, VkBuffer o, const VkAllocationCallbacks* a);
VKAPI_ATTR void VKAPI_CALL ffxps5_vkGetBufferMemoryRequirements(VkDevice d, VkBuffer o, VkMemoryRequirements* r);
VKAPI_ATTR VkResult VKAPI_CALL ffxps5_vkAllocateMemory(VkDevice d, const VkMemoryAllocateInfo* i, const VkAllocationCallbacks* a,
                                                      VkDeviceMemory* o);
#ifdef __cplusplus
}
#endif
#define vkGetDeviceProcAddr ffxps5_vkGetDeviceProcAddr
#define vkEnumerateDeviceExtensionProperties ffxps5_vkEnumerateDeviceExtensionProperties
#define vkGetPhysicalDeviceMemoryProperties ffxps5_vkGetPhysicalDeviceMemoryProperties
#define vkGetPhysicalDeviceProperties ffxps5_vkGetPhysicalDeviceProperties
#define vkGetPhysicalDeviceProperties2 ffxps5_vkGetPhysicalDeviceProperties2
#define vkGetPhysicalDeviceFeatures2 ffxps5_vkGetPhysicalDeviceFeatures2
#define vkCreateImage ffxps5_vkCreateImage
#define vkDestroyImage ffxps5_vkDestroyImage
#define vkGetImageMemoryRequirements ffxps5_vkGetImageMemoryRequirements
#define vkCreateBuffer ffxps5_vkCreateBuffer
#define vkDestroyBuffer ffxps5_vkDestroyBuffer
#define vkGetBufferMemoryRequirements ffxps5_vkGetBufferMemoryRequirements
#define vkAllocateMemory ffxps5_vkAllocateMemory
#endif /* FFXPS5_VK_RENAME */

#endif /* FFX_PS5_SHIM_H */
