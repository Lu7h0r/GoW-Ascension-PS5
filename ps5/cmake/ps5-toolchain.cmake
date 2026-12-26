# SPDX-License-Identifier: GPL-3.0-or-later (after PS5_Vulkan's build scripts)
# CMake toolchain for the PS5 title build (scripts/ps5/build-gowa-ps5.sh): LLVM 22's clang for the
# x86_64-sie-ps5 target with the payload SDK's headers and libc++ (mihawk-99/PS5_PayloadSDK, as PS5_Vulkan
# fetches it), the same flags as PS5_Vulkan's tooling/prospero-clang18 wrapper. Executables are linked by
# ps5.cmake's rule (ps5-link.sh: PS5_Vulkan's RADV title link, then ps5-native-tool), not by CMake's own.
#
#   source ~/ps5-build/env.sh
#   cmake -DCMAKE_TOOLCHAIN_FILE=<this file> -DGOWA_PS5=ON ...
set(CMAKE_SYSTEM_NAME FreeBSD)   # the SDK's headers are FreeBSD's; CMake's UNIX branches apply
set(CMAKE_SYSTEM_VERSION 9)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

if(DEFINED ENV{PS5_PAYLOAD_SDK})
    set(PS5_SDK "$ENV{PS5_PAYLOAD_SDK}" CACHE PATH "The PS5 payload SDK (PS5_Vulkan/.deps/native/ps5-payload-sdk)")
else()
    set(PS5_SDK "$ENV{HOME}/ps5-build/PS5_Vulkan/.deps/native/ps5-payload-sdk" CACHE PATH "The PS5 payload SDK")
endif()
if(DEFINED ENV{PS5_CLANG})
    set(_ps5_clang "$ENV{PS5_CLANG}")
else()
    set(_ps5_clang /usr/bin/clang-22)
endif()
string(REGEX REPLACE "clang(-[0-9]+)?$" "clang++\\1" _ps5_clangxx "${_ps5_clang}")
set(CMAKE_C_COMPILER "${_ps5_clang}")
set(CMAKE_CXX_COMPILER "${_ps5_clangxx}")
set(CMAKE_ASM_COMPILER "${_ps5_clang}")
set(CMAKE_C_COMPILER_TARGET x86_64-sie-ps5)
set(CMAKE_CXX_COMPILER_TARGET x86_64-sie-ps5)
set(CMAKE_ASM_COMPILER_TARGET x86_64-sie-ps5)
find_program(CMAKE_AR NAMES llvm-ar-22 llvm-ar REQUIRED)
find_program(CMAKE_RANLIB NAMES llvm-ranlib-22 llvm-ranlib REQUIRED)
find_program(CMAKE_NM NAMES llvm-nm-22 llvm-nm)

# The wrapper's flags; IEEE denormals, as the title's startup sets the IEEE MXCSR (app_crt.cpp).
# Thread-locals are native (%fs-relative, as in the PS4 build) since v00.10: the wrapper's -femulated-tls made every
# access a call to __emutls_get_address and libkernel's pthread_getspecific, ~10% of the PS5's CPU time in v00.09
# (the SPU code's trampoline and drain variables). ps5-native-tool writes PT_TLS; ps5_kit.c checks the thread-locals
# at startup and stops with a message if the console laid them out differently. GOWA_PS5_EMUTLS=1 in the
# environment of the build: emulated again. The prebuilt libraries (vkd3d, RADV, FFmpeg) keep theirs.
if("$ENV{GOWA_PS5_EMUTLS}" STREQUAL "1")
    set(_ps5_tls "-femulated-tls")
else()
    set(_ps5_tls "-fno-emulated-tls")
endif()
set(_ps5_flags "-fvisibility-nodllstorageclass=default -isysroot ${PS5_SDK} -fno-stack-protector -fno-plt ${_ps5_tls} -fdenormal-fp-math=ieee")
set(CMAKE_C_FLAGS_INIT "${_ps5_flags} -isystem ${PS5_SDK}/target/include")
set(CMAKE_CXX_FLAGS_INIT "${_ps5_flags} -isystem ${PS5_SDK}/target/include/c++/v1 -isystem ${PS5_SDK}/target/include")
set(CMAKE_ASM_FLAGS_INIT "${_ps5_flags}")

# Probe programs are not linked (a PS5 executable needs ps5.cmake's link rule).
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH "${PS5_SDK}/target")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# pthreads are in libkernel (no -lpthread needed); FindThreads reads this.
set(CMAKE_THREAD_LIBS_INIT "")
set(CMAKE_HAVE_THREADS_LIBRARY 1)
set(CMAKE_USE_PTHREADS_INIT 1)
set(THREADS_PREFER_PTHREAD_FLAG OFF)
