#!/usr/bin/env bash
# The host pieces RADV's build needs for its OpenCL kernels (mesa_clc, vtn_bindgen2), without root, on LLVM 22
# (what PS5_Vulkan's build uses; meson takes the newest llvm-config it finds): Ubuntu's dev packages unpacked
# into ~/ps5-build/hostroot22, a merged LLVM 22 tree (the system's llvm-22 + the unpacked clang dev files),
# llvm-config-22/llvm-config reporting it, pkg-config files moved there, and the venv with meson.
set -euo pipefail
V=22
B=~/ps5-build
H=$B/hostroot$V
mkdir -p "$B/debs$V" "$H"
cd "$B/debs$V"
pkgs=(libclang-$V-dev libclang-cpp$V-dev libclc-$V libclc-$V-dev libllvmspirvlib-$V-dev libllvmspirvlib$V.1
      spirv-tools spirv-tools-dev spirv-tools-headers glslang-tools spirv-headers)
for p in "${pkgs[@]}"; do
    ls "${p}"_*.deb >/dev/null 2>&1 || apt-get download "$p" >/dev/null
done
for d in *.deb; do dpkg -x "$d" "$H"; done

L=$H/llvm-$V
mkdir -p "$L"
for sub in include lib share bin; do
    mkdir -p "$L/$sub"
    for e in /usr/lib/llvm-$V/$sub/*; do
        [ -e "$L/$sub/$(basename "$e")" ] || [ -L "$L/$sub/$(basename "$e")" ] || ln -s "$e" "$L/$sub/$(basename "$e")"
    done
    if [ -d "$H/usr/lib/llvm-$V/$sub" ]; then
        for e in "$H/usr/lib/llvm-$V/$sub"/*; do
            n="$L/$sub/$(basename "$e")"
            [ -L "$n" ] && rm "$n"
            [ -e "$n" ] || ln -s "$e" "$n"
        done
    fi
done
# dev-package .so links that point at runtime libraries installed in the system (relative targets)
fix_links() {
    while IFS= read -r so; do
        t=$(readlink "$so")
        case $t in /*) continue ;; esac
        [ -e "$(dirname "$so")/$t" ] && continue
        for d in /usr/lib/x86_64-linux-gnu /usr/lib/llvm-$V/lib; do
            if [ -e "$d/$t" ]; then ln -sf "$d/$t" "$so"; break; fi
        done
    done < <(find "$1" -type l -name "*.so*")
}
fix_links "$H/usr"
for so in libclang-cpp.so libclang.so; do
    t=$(readlink "$H/usr/lib/llvm-$V/lib/$so" 2>/dev/null || true)
    if [ -n "$t" ]; then
        rm -f "$L/lib/$so"
        case $t in /*) ln -s "$t" "$L/lib/$so" ;; *) ln -s "$H/usr/lib/llvm-$V/lib/$t" "$L/lib/$so" ;; esac
    fi
done

mkdir -p "$H/bin"
for name in llvm-config-$V llvm-config; do
    cat > "$H/bin/$name" <<EOF
#!/usr/bin/env bash
/usr/bin/llvm-config-$V "\$@" | sed -e "s#/usr/lib/llvm-$V#$L#g"
EOF
    chmod +x "$H/bin/$name"
done

mkdir -p "$H/pkgconfig"
while IFS= read -r pc; do
    sed -e "s#^prefix=/usr#prefix=$H/usr#" -e "s#=/usr/lib/llvm-$V#=$L#g" \
        -e "s#^libdir=/usr#libdir=$H/usr#" -e "s#^includedir=/usr#includedir=$H/usr#" \
        -e "s#^libexecdir=/usr#libexecdir=$H/usr#" "$pc" > "$H/pkgconfig/$(basename "$pc")"
done < <(find "$H/usr" -name "*.pc")
# Ubuntu's LLVMSPIRVLib.pc says lib/, the library is in lib/x86_64-linux-gnu/
sed -i "s#^libdir=\${prefix}/lib\$#libdir=\${prefix}/lib/x86_64-linux-gnu#" "$H/pkgconfig/LLVMSPIRVLib.pc"

if [ ! -x "$B/venv/bin/meson" ]; then
    python3 -m venv "$B/venv"
    "$B/venv/bin/pip" install -q meson mako pyyaml packaging
fi

echo "hostroot: $H"
for pc in "$H/pkgconfig"/*.pc; do echo "$(basename "$pc"): $(PKG_CONFIG_PATH=$H/pkgconfig pkg-config --modversion "$(basename "$pc" .pc)")"; done
"$H/bin/llvm-config-$V" --version --libdir
ls -la "$L/lib/libclang-cpp.so"
ls "$(PKG_CONFIG_PATH=$H/pkgconfig pkg-config --variable=libexecdir libclc)" | head -2
