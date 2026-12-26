/* NOT AMD's file: the PS5 build's stand-in for the SDK's api/internal/ffx_backends.h (which pulls in the ffx_api
 * provider machinery and a driver-provider class the SDK's source drop does not contain). Frame interpolation and
 * optical flow (framegeneration/fsr3/internal/*.cpp, included as "../../../api/internal/ffx_backends.h") need only
 * these two declarations, for their GPU-memory queries; ps5/gpu/ps5_fg.cpp defines them over the VK backend.
 * Same declarations as AMD's header (FidelityFX SDK 2.4.0, MIT). */
#pragma once
#include "ffx_interface.h"

FfxErrorCode GetResourceSizeFromDescription(FfxDevice device, const FfxCreateResourceDescription* createResourceDescription,
                                            uint64_t* sizeInBytes, uint64_t* alignment = nullptr);
FfxErrorCode GetBackendContextGpuMemoryUsage(FfxDevice device, size_t contextCount, uint64_t* byteCount);
