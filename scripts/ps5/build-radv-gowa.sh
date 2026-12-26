#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later (after PS5_Vulkan's build scripts)
# RADV for God of War: Ascension's PS5 title (PPSA98200) only: PS5_Vulkan's RADV at its pinned Mesa revision
# with this port's winsys patch (ps5/patches/radv-gowa.patch), built the way PS5_Vulkan's tools/build-radv.sh builds
# its release variant, but in ~/ps5-build/radv-work, into ~/ps5-build/radv-gowa. PS5_Vulkan and its .deps are only read: the payload
# SDK, the cross file, the host-built mesa_clc and vtn_bindgen2 (.deps/work/radv-clc-bin) and, for a fresh
# source tree, .deps/work/radv-src.
#
#   source ~/ps5-build/env.sh
#   bash scripts/ps5/build-radv-gowa.sh
#
# Output, in radv-release's layout: lib/libvulkan_radeon.ps5.a, include/{vulkan,vk_video}, PROVENANCE.txt. The build id is the stock build's (the revision), so the pipeline-cache UUID and the
# shader cache stay the stock build's: the patch changes no compiled shader.
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
here=${RADV_WORK:-$HOME/ps5-build/radv-work}
mkdir -p "$here"
V=${PS5_VULKAN:-$HOME/ps5-build/PS5_Vulkan}
revision=1ba9874f478657ccf6da72ce55f0260164cc0bd0
src="$here/radv-src"
build="$here/build"
install=${GOWA_RADV_DIR:-$HOME/ps5-build/radv-gowa}
patch_file="$repo/ps5/patches/radv-gowa.patch"
sdk="$V/.deps/native/ps5-payload-sdk"
clc_bin="$V/.deps/work/radv-clc-bin"
meson=${MESON:-$(command -v meson || echo "$HOME/ps5-build/venv/bin/meson")}
ninja=${NINJA:-$(command -v ninja || echo "$HOME/.local/bin/ninja")}
jobs=${JOBS:-$(nproc)}

[[ -x $meson && -x $ninja ]] || { echo "meson and ninja are needed (source ~/ps5-build/env.sh)" >&2; exit 2; }
[[ -f $sdk/.ps5-sdk-revision ]] || { echo "no payload SDK at $sdk" >&2; exit 2; }
[[ -x $clc_bin/mesa_clc && -x $clc_bin/vtn_bindgen2 ]] ||
    { echo "no host mesa_clc/vtn_bindgen2 in $clc_bin (PS5_Vulkan's tools/build-radv.sh makes them)" >&2; exit 2; }

# A fresh source tree: PS5_Vulkan's export of the pinned revision, copied, then the patch.
if [[ ! -f $src/.revision ]]; then
    [[ $(cat "$V/.deps/work/radv-src/.revision" 2>/dev/null) == "$revision" ]] ||
        { echo "$V/.deps/work/radv-src is not at $revision" >&2; exit 2; }
    rsync -a "$V/.deps/work/radv-src/" "$src/"
    patch -d "$src" -p1 --forward < "$patch_file"
fi
[[ $(<"$src/.revision") == "$revision" ]] || { echo "$src is not at $revision" >&2; exit 2; }
grep -q "radv_ps5_tuning" "$src/src/amd/vulkan/winsys/ps5/radv_ps5_winsys.c" ||
    { echo "$src does not carry radv-gowa.patch (patch -d $src -p1 < $patch_file)" >&2; exit 2; }

export PATH="$clc_bin:$PATH"
constants="$here/radv-cross-constants.ini"
printf "[constants]\nsdk = '%s'\n" "$sdk" > "$constants"
# tools/build-radv.sh's release options, unchanged.
options=(-Dvulkan-drivers=amd -Dgallium-drivers= -Dplatforms= -Dradv-winsys=ps5
    -Dllvm=disabled -Damd-use-llvm=false -Dvideo-codecs=
    -Dbuildtype=debugoptimized -Db_ndebug=true
    -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dopengl=false -Dgles1=disabled -Dgles2=disabled
    -Dvalgrind=disabled -Dlibunwind=disabled -Dzstd=disabled -Dzlib=enabled --force-fallback-for=zlib
    -Dexpat=disabled -Dxmlconfig=disabled -Dshader-cache=enabled -Dbuild-tests=false -Dvulkan-layers= -Dtools=
    -Dmesa-clc=system)
if [[ ! -f $build/build.ninja ]]; then
    "$meson" setup "$build" "$src" --cross-file "$constants" --cross-file "$V/tooling/radv/ps5-cross.ini" \
        "${options[@]}" -Dradv-build-id="$revision" > "$build.setup.log" 2>&1 ||
        { tail -20 "$build.setup.log" >&2; exit 1; }
fi
"$ninja" -C "$build" -j "$jobs" src/amd/vulkan/libvulkan_radeon.a > "$build.log" 2>&1 ||
    { grep -E "error|FAILED" "$build.log" | head -20 >&2; exit 1; }

rm -rf "$install.new"
mkdir -p "$install.new/lib" "$install.new/include"
cp "$build/src/amd/vulkan/libvulkan_radeon.a" "$install.new/lib/libvulkan_radeon.ps5.a"
cp -r "$src/include/vulkan" "$install.new/include/vulkan"
cp -r "$src/include/vk_video" "$install.new/include/vk_video" 2>/dev/null || true
cat > "$install.new/PROVENANCE.txt" <<PROV
RADV for the PlayStation 5, God of War: Ascension's build (build-radv-gowa.sh)
fork: PS5_Mesa (via $V/.deps/work/radv-src)
revision: $revision
patch: radv-gowa.patch, sha256 $(sha256sum "$patch_file" | cut -d' ' -f1)
assertions: off
build id: $revision (the stock build's: same pipeline-cache UUID)
sdk: $(cat "$sdk/.ps5-sdk-revision")
archive sha256: $(sha256sum "$install.new/lib/libvulkan_radeon.ps5.a" | cut -d' ' -f1)
PROV
rm -rf "$install"
mv "$install.new" "$install"
echo "==> [radv-gowa] built RADV (release + radv-gowa.patch) at ${revision:0:12} into $install"
