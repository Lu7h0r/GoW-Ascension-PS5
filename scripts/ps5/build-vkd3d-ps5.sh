#!/usr/bin/env bash
# vkd3d 2.1 (WineHQ's D3D12 on Vulkan, LGPL-2.1) for the PS5: ps4-kit's gpu/build-vkd3d.sh for the PS5 target, with
# the shader compiler built from source too (its HLSL and preprocessor parsers from bison/flex on the host; the PS4
# build used a prebuilt archive). For a title that links RADV from PS5_Mesa (tools/radv-link.sh).
#
#   libvkd3d.a         the D3D12 implementation + vkd3d-common's blob.c
#   libvkd3d-utils.a   D3DCreateBlob, D3DReflect, D3D12SerializeRootSignature, ... (its D3D12CreateDevice and
#                      D3DCompile renamed vkd3d_utils_*: the title defines the real ones, as ps4-kit does)
#   libvkd3d-shader.a  DXBC/HLSL -> SPIR-V + vkd3d-common
#
#   source ~/ps5-build/env.sh; bash ~/ps5-build/build-vkd3d-ps5.sh
set -euo pipefail
SRC="${VKD3D_SRC:-$HOME/ps5-build/vkd3d-2.1}"   # ps4-kit's source; vkd3d_windows.h: __stdcall native on __PROSPERO__
OUT="${PS5_VKD3D_BUILD:-$HOME/ps5-build/vkd3d-v0102}"   # v01.02: with the word locks (ps5/patches)
VK="${PS5_VULKAN:-$HOME/ps5-build/PS5_Vulkan}"
VKINC="$VK/.deps/native/radv-release/include"
CC=(sh "$VK/tooling/prospero-clang18")
OBJCOPY=$(command -v llvm-objcopy-22)
AR=$(command -v llvm-ar-22)
[ -f "$SRC/libs/vkd3d/device.c" ] || { echo "vkd3d source missing at $SRC" >&2; exit 1; }
[ -f "$VKINC/vulkan/vulkan.h" ] || { echo "RADV headers missing ($VKINC): tools/build-radv.sh release first" >&2; exit 1; }
[ -n "${PS5_PAYLOAD_SDK:-}" ] || { echo "PS5_PAYLOAD_SDK unset: source ~/ps5-build/env.sh" >&2; exit 1; }

mkdir -p "$OUT/include" "$OUT/obj" "$OUT/gen"
cat > "$OUT/include/config.h" <<'CONFIG'
/* vkd3d 2.1 on the PS5 (build-vkd3d-ps5.sh) */
#define HAVE_ATOMIC_EXCHANGE_N 1
#define HAVE_BUILTIN_ADD_OVERFLOW 1
#define HAVE_BUILTIN_CLZ 1
#define HAVE_BUILTIN_CTZ 1
#define HAVE_BUILTIN_POPCOUNT 1
#define HAVE_INTTYPES_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_SYNC_ADD_AND_FETCH 1
#define HAVE_SYNC_BOOL_COMPARE_AND_SWAP 1
#define HAVE_PTHREAD_H 1
#define HAVE_STRINGS_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_UNISTD_H 1
#define HAVE_WCHAR_H 1
#define PACKAGE_NAME "vkd3d"
#define PACKAGE_VERSION "2.1"
#define PACKAGE_STRING "vkd3d 2.1"
#define PACKAGE_BUGREPORT ""
#define PACKAGE_TARNAME "vkd3d"
#define PACKAGE_URL ""
#define VERSION "2.1"
#define SONAME_LIBVULKAN "libvulkan.so.1"
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
CONFIG
echo '#define VKD3D_VCS_ID " (ps5)"' > "$OUT/include/vkd3d_version.h"

# the parsers vkd3d-shader's Makefile generates
for p in hlsl preproc; do
    if [ ! -f "$OUT/gen/$p.tab.c" ] || [ "$SRC/libs/vkd3d-shader/$p.y" -nt "$OUT/gen/$p.tab.c" ]; then
        bison -d -o "$OUT/gen/$p.tab.c" "$SRC/libs/vkd3d-shader/$p.y"
        flex -o "$OUT/gen/$p.yy.c" "$SRC/libs/vkd3d-shader/$p.l"
    fi
done

# TRACE/WARN compiled out of libvkd3d and its utils (a getenv-checked call on every D3D12 call); the shader compiler
# keeps them: its channel traces (TRACE_(copyprop)) have no compiled-out form
QUIET="-DVKD3D_NO_TRACE_MESSAGES -DVKD3D_NO_DEBUG_MESSAGES"
CFLAGS=(-O2 -std=gnu11 -ffunction-sections -fdata-sections
        -I"$OUT/include" -I"$SRC/include" -I"$SRC/include/private" -I"$VKINC" -Wno-everything)

compile() {   # <archive> <defines> <sources...> (paths relative to $SRC, or absolute)
    local lib="$1" defs="$2"; shift 2
    local objs=() pids=()
    mkdir -p "$OUT/obj/$lib"
    for c in "$@"; do
        local path="$c"
        [ "${c:0:1}" = / ] || path="$SRC/$c"
        local o="$OUT/obj/$lib/$(basename "${path%.c}").o"
        # shellcheck disable=SC2086
        "${CC[@]}" "${CFLAGS[@]}" $defs -I"$(dirname "$path")" -I"$SRC/libs/vkd3d-shader" -I"$OUT/gen" \
            -c "$path" -o "$o" &
        pids+=($!); objs+=("$o")
    done
    local failed=0
    for p in "${pids[@]}"; do wait "$p" || failed=1; done
    [ $failed = 0 ] || { echo "$lib: compile failed" >&2; exit 1; }
    for o in "${objs[@]}"; do
        for sym in ${RENAME:-}; do "$OBJCOPY" --redefine-sym "$sym=vkd3d_utils_$sym" "$o"; done
    done
    rm -f "$OUT/$lib"
    "$AR" rcs "$OUT/$lib" "${objs[@]}"
    echo "$lib: ${#objs[@]} objects"
}

compile libvkd3d.a "-DLIBVKD3D_SOURCE $QUIET" \
    libs/vkd3d/cache.c libs/vkd3d/command.c libs/vkd3d/device.c libs/vkd3d/resource.c libs/vkd3d/state.c \
    libs/vkd3d/utils.c libs/vkd3d/vkd3d_main.c libs/vkd3d-common/blob.c
RENAME="D3D12CreateDevice D3DCompile" compile libvkd3d-utils.a "-DLIBVKD3D_UTILS_SOURCE $QUIET" \
    libs/vkd3d-utils/reflection.c libs/vkd3d-utils/vkd3d_utils_main.c
# the SPIR-V headers (Khronos, spirv-headers unpacked into hostroot22 by setup-hostroot22.sh)
SPIRV_INC="${SPIRV_HEADERS_INCLUDE:-$HOME/ps5-build/hostroot22/usr/include}"
[ -f "$SPIRV_INC/spirv/unified1/spirv.h" ] || { echo "SPIR-V headers missing ($SPIRV_INC)" >&2; exit 1; }
compile libvkd3d-shader.a "-DLIBVKD3D_SHADER_SOURCE -DVKD3D_DEBUG_ENV=VKD3D_SHADER_DEBUG -DHAVE_SPIRV_UNIFIED1_SPIRV_H -DHAVE_SPIRV_UNIFIED1_GLSL_STD_450_H -I$SPIRV_INC" \
    libs/vkd3d-shader/checksum.c libs/vkd3d-shader/d3d_asm.c libs/vkd3d-shader/d3dbc.c libs/vkd3d-shader/dxbc.c \
    libs/vkd3d-shader/dxil.c libs/vkd3d-shader/fx.c libs/vkd3d-shader/glsl.c libs/vkd3d-shader/hlsl.c \
    libs/vkd3d-shader/hlsl_codegen.c libs/vkd3d-shader/hlsl_constant_ops.c libs/vkd3d-shader/ir.c \
    libs/vkd3d-shader/msl.c libs/vkd3d-shader/spirv.c libs/vkd3d-shader/tpf.c libs/vkd3d-shader/vkd3d_shader_main.c \
    "$OUT/gen/hlsl.tab.c" "$OUT/gen/hlsl.yy.c" "$OUT/gen/preproc.tab.c" "$OUT/gen/preproc.yy.c" \
    libs/vkd3d-common/debug.c libs/vkd3d-common/error.c libs/vkd3d-common/memory.c libs/vkd3d-common/utf8.c
echo "-> $OUT"
