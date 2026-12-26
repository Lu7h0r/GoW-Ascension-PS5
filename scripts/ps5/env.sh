# source ~/ps5-build/env.sh: the PS5 build's host tools without root (hostroot22: LLVM 22's clang dev files,
# libclc, the SPIR-V translator and tools, glslangValidator, unpacked from Ubuntu's packages; the venv's meson)
H=$HOME/ps5-build/hostroot22
export PATH="$H/bin:$H/usr/bin:$HOME/ps5-build/venv/bin:$PATH"
export PKG_CONFIG_PATH="$H/pkgconfig"
export LD_LIBRARY_PATH="$H/usr/lib/x86_64-linux-gnu:$H/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export PS5_CLANG=/usr/bin/clang-22
export PS5_PAYLOAD_SDK="$HOME/ps5-build/PS5_Vulkan/.deps/native/ps5-payload-sdk"
export LLVM_CONFIG=/usr/bin/llvm-config-22   # the SDK compiles with LLVM 22 (PS5_Vulkan: clang 18 leaves weak entry points at default visibility)
