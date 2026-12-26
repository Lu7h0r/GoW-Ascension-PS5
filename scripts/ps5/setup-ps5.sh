#!/usr/bin/env bash
# The PS5 build environment in WSL, from nothing (2026-11-30): ~/ps5-build with
#   PS5_Vulkan     mihawk-99/PS5_Vulkan (GPL-3): the RADV build and link recipes, ps5-native-tool, libc.prx
#   PS5_Mesa       mihawk-99/PS5_Mesa at the revision tools/build-radv.sh pins (RADV with a PS5 winsys)
#   PS5_PayloadSDK mihawk-99/PS5_PayloadSDK at the revision tools/setup-native-dependencies.sh pins
#   hostroot22/    the host dev files the RADV build needs, without root (setup-hostroot22.sh)
#   vkd3d-v0102/   vkd3d 2.1 for the PS5 (build-vkd3d-ps5.sh, from ps4-kit's source with ps5/patches)
# and builds: the release RADV archive, the project's RADV smoke title (dist/PPSA99014), vkd3d.
#
#   bash scripts/ps5/setup-ps5.sh        (WSL; network needed for the clones and Ubuntu's packages)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
B=~/ps5-build
mkdir -p "$B"
cp "$HERE/env.sh" "$HERE/setup-hostroot22.sh" "$HERE/build-vkd3d-ps5.sh" "$B/"

pinned_clone() {   # <dir> <repo> <revision>
    if [ ! -d "$B/$1" ]; then
        git init -q "$B/$1"
        git -C "$B/$1" remote add origin "https://github.com/$2"
        git -C "$B/$1" fetch -q --depth 1 origin "$3"
        git -C "$B/$1" checkout -q FETCH_HEAD
    fi
}
[ -d "$B/PS5_Vulkan" ] || git clone -q --depth 1 https://github.com/mihawk-99/PS5_Vulkan "$B/PS5_Vulkan"
mesa_rev=$(grep -o "PS5_MESA_REVISION:-[0-9a-f]*" "$B/PS5_Vulkan/tools/build-radv.sh" | cut -d- -f2)
sdk_rev=$(grep -o "^sdk_revision=[0-9a-f]*" "$B/PS5_Vulkan/tools/setup-native-dependencies.sh" | cut -d= -f2)
pinned_clone PS5_Mesa mihawk-99/PS5_Mesa "$mesa_rev"
pinned_clone PS5_PayloadSDK mihawk-99/PS5_PayloadSDK "$sdk_rev"

bash "$B/setup-hostroot22.sh" > /dev/null
# shellcheck source=/dev/null
source "$B/env.sh"
cd "$B/PS5_Vulkan"
bash tools/setup-native-dependencies.sh > /dev/null
Z=.deps/native/zlib/root/usr
mkdir -p build/host
[ -x build/host/ps5-native-tool ] || clang++-22 -std=c++20 -O2 -I "$Z/include" tooling/native/native_app_builder.cpp \
    tooling/native/self_container.cpp tooling/native/elf_object.cpp tooling/native/sce_module_writer.cpp \
    "$Z/lib/libz.a" -o build/host/ps5-native-tool
[ -f runtime/libc.prx ] || bash tools/rebuild-libc.sh
bash tools/build-radv.sh release
RADV_ARCHIVE="$PWD/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a" bash tools/build-radv-title.sh

# ps4-kit's vkd3d 2.1 source with this port's patch: __stdcall as the target has it (no ms_abi), pipeline and occlusion work, and
# the mutexes as words of its own (v01.02: a pthread mutex in each resource emptied libkernel's pool in 40 minutes)
VKSRC="${VKD3D_SOURCE:-$HOME/ps4kit-build/src/vkd3d-2.1}"
if [ ! -d "$B/vkd3d-2.1" ]; then
    cp -a "$VKSRC" "$B/vkd3d-2.1"
    patch -d "$B/vkd3d-2.1" -p1 < "$HERE/../../ps5/patches/vkd3d-2.1-gowa-ps5.patch"
fi
bash "$B/build-vkd3d-ps5.sh"
echo "PS5 build environment ready in $B"
