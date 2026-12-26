#!/usr/bin/env bash
# Builds the PS5 D3D12 smoke test (ps5/tests/d3d12_smoke.c + ps5/gpu/ps5_d3d12.c on vkd3d 2.1 and RADV) into the
# title folder out/ps5/PPSA98201 ("GoW PS5 D3D12 test"). WSL, after scripts/ps5/setup-ps5.sh:
#
#   source ~/ps5-build/env.sh; bash scripts/ps5/build-d3d12-smoke.sh
#   py -3 scripts/ps5/ftp-deploy.py out/ps5/PPSA98201 <ps5 ip> 2120      (Windows: sets eboot.bin to 755)
#
# The link is PS5_Vulkan's for titles with RADV (tools/radv-link.sh, as tools/build-radv-title.sh uses it): the RADV
# archive whole, the SDK's libc++/libc++abi/libunwind, its platform layer, the AGC link stubs; then ps5-native-tool
# makes the PS5 ELF and the fake-signed SELF.
set -euo pipefail
HERE="$(cd "$(dirname "$0")/../.." && pwd)"
B=~/ps5-build
V="$B/PS5_Vulkan"
SDK="$V/.deps/native/ps5-payload-sdk"
RADV="$V/.deps/native/radv-release"
VKD3D="$B/vkd3d"
VKD3D_SRC="$B/vkd3d-2.1"
KIT_D3D="${PS4_KIT:-$HOME/ps4-kit}/gpu/include/d3d"
TOOL="$V/build/host/ps5-native-tool"
WORK="$B/build/d3d12-smoke"
TITLE=PPSA98201
APP="$HERE/out/ps5/$TITLE"
for f in "$RADV/lib/libvulkan_radeon.ps5.a" "$VKD3D/libvkd3d.a" "$TOOL" "$V/runtime/libc.prx" "$KIT_D3D/ps4_dxgi_complete.h"; do
    [ -e "$f" ] || { echo "missing $f (scripts/ps5/setup-ps5.sh)" >&2; exit 2; }
done
[ -n "${PS5_PAYLOAD_SDK:-}" ] || { echo "source ~/ps5-build/env.sh first" >&2; exit 2; }

mkdir -p "$WORK/obj" "$WORK/stubs"
cc() { PS5_PAYLOAD_SDK="$SDK" sh "$V/tooling/prospero-clang18" "$@"; }
INC=(-I "$VKD3D_SRC/include" -I "$RADV/include" -I "$KIT_D3D" -I "$HERE/ps5/gpu")
CFLAGS=(-std=gnu11 -O2 -Wall -Wno-unused-function -ffunction-sections -fdata-sections)

cc "${CFLAGS[@]}" "${INC[@]}" -c "$HERE/ps5/gpu/ps5_d3d12.c" -o "$WORK/obj/ps5_d3d12.o"
cc "${CFLAGS[@]}" "${INC[@]}" -c "$HERE/ps5/tests/d3d12_smoke.c" -o "$WORK/obj/d3d12_smoke.o"
cc -std=c++20 -O2 -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections \
    -c "$V/tooling/native/app_crt.cpp" -o "$WORK/obj/app_crt.o"
cc -std=c++20 -O2 -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections \
    -c "$V/tooling/native/app_cpp_runtime.cpp" -o "$WORK/obj/app_cpp_runtime.o"

# AGC comes from system modules; these host-link stubs only name the imports (as build-radv-title.sh)
stub() {
    cc -std=c11 -O2 -fPIC -c "$V/$2" -o "$WORK/obj/$1_stub.o"
    "$SDK/bin/prospero-lld" --shared -soname "$1.prx" -o "$WORK/stubs/$1.so" "$WORK/obj/$1_stub.o"
}
stub libSceAgc vendor/ps5/sdk/stubs/agc_canary_link_stub.c
stub libSceAgcDriver vendor/ps5/sdk/stubs/agc_driver_canary_link_stub.c

# shellcheck source=/dev/null
source "$V/tools/radv-link.sh"
radv_link_recipe "$V" "$SDK" "$RADV/lib/libvulkan_radeon.ps5.a" || exit 2
"$SDK/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
    --version-script "$V/tooling/native/app-symbols.map" --exclude-libs=ALL \
    -e _start -o "$WORK/llvm-pie.elf" \
    "$WORK/obj/app_crt.o" "$WORK/obj/app_cpp_runtime.o" "$WORK/obj/d3d12_smoke.o" "$WORK/obj/ps5_d3d12.o" \
    "$VKD3D/libvkd3d-utils.a" "$VKD3D/libvkd3d.a" "$VKD3D/libvkd3d-shader.a" \
    "$WORK/stubs/libSceAgc.so" "$WORK/stubs/libSceAgcDriver.so" \
    "${radv_link_inputs[@]}" \
    --as-needed "$SDK"/target/lib/*.so
"$TOOL" link --in "$WORK/llvm-pie.elf" --out "$WORK/eboot.elf" \
    --stub-dir "$SDK/target/lib" --stub "$WORK/stubs/libSceAgc.so" \
    --stub "$WORK/stubs/libSceAgcDriver.so" --module-sdk 0x02000009 \
    --companion-sdk 0x08050001 --file-name eboot.elf

rm -rf -- "$APP"
mkdir -p "$APP/sce_sys" "$APP/sce_module"
"$TOOL" self --sign --in "$WORK/eboot.elf" --out "$APP/eboot.bin" --magic 0x1D3D154F
python3 - "$V/sce_sys/param-radv.json" "$APP/sce_sys/param.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
d["titleId"] = "PPSA98201"
d["conceptId"] = "98201"
d["contentId"] = "UP9000-PPSA98201_00-GOWAD3D12TEST001"
d["localizedParameters"]["en-US"]["titleName"] = "GoW PS5 D3D12 test"
json.dump(d, open(sys.argv[2], "w"), indent=2)
PY
for asset in icon0.png pic0.dds pic1.dds; do
    [ -f "$V/sce_sys/$asset" ] && cp "$V/sce_sys/$asset" "$APP/sce_sys/$asset"
done
cp "$V/runtime/libc.prx" "$APP/sce_module/libc.prx"
"$TOOL" self --inspect --file "$APP/eboot.bin" > /dev/null
echo "D3D12 smoke title: $APP ($(stat -c %s "$APP/eboot.bin") bytes)"
