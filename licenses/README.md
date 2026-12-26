# Third-party licences

What this source release contains or builds against, and the licence of each.

| Component | Where | Licence | Text |
|---|---|---|---|
| ps3recomp (runtime, translators, system libraries) | `ps3kit/` | MIT | `ps3recomp-MIT.txt` |
| AMD FidelityFX SDK headers (FSR 3, PC); FSR 3 frame interpolation, optical flow, Vulkan backend and FSR 1 sources (PS5) | `ps3kit/libs/video/third_party/ffx/`, `ps3kit/libs/video/rsx_fsr1_ps5.h` (EASU) | MIT | `FidelityFX-MIT.md` (lists every file) |
| SMAA | `ps3kit/libs/video/third_party/smaa/`, `rsx_smaa_embed.inc` | MIT | `SMAA-MIT.txt` |
| PS5_Vulkan's link script and link recipe, adapted | `ps5/cmake/ps5-pie-tls.ld`, `ps5/cmake/ps5-link.sh`, `ps5/cmake/ps5-toolchain.cmake`, `scripts/ps5/build-radv-gowa.sh` (after mihawk-99/PS5_Vulkan) | GPL-3.0-or-later | `GPL-3.0.txt` |
| Mesa RADV, PS5 winsys (a patch for it) | `ps5/patches/radv-gowa.patch` | MIT (Mesa) | in the patched files' headers |
| vkd3d 2.1 (a patch for it) | `ps5/patches/vkd3d-2.1-gowa-ps5.patch` | LGPL-2.1-or-later | `LGPL-2.1.txt` |
| LLVM compiler-rt's profile runtime | `ps5/pgo/compiler-rt/` | Apache-2.0 with LLVM exceptions | in the file headers |
| otavix010/gow-ascension-pc, native EDGE routines | `ascension/host/spu/edge_otavix/` | MIT | `LICENSE` in that folder |
| rigaz29/Ascension-R, native SPU routines | `ascension/host/spu/edge_rigaz/`, `ascension/host/spu/g6_noise.c` | MIT | `LICENSE` in that folder |
| ATRAC3 / ATRAC3+ decoder (from PPSSPP, originally FFmpeg) | `ps3kit/third_party/at3_standalone/` | LGPL-2.1 | `LGPL-2.1.txt` |
| stb_image, stb_image_write | `ps3kit/libs/codec/` | public domain / MIT | in the headers |
| RPCS3 (`Crypto/unself.cpp`, ported) | `ascension/launcher/app/unself.py` | GPL-2.0 | `GPL-2.0.txt` |
| decrypt_self.py (Twisted Metal port) | `ascension/tools/decrypt_self.py` | MIT | in the file header |
| Cinzel font | `ascension/launcher/Cinzel-Black.ttf` | SIL OFL 1.1 | `Cinzel-OFL-1.1.txt` |
| Lato font, subsets renamed "GoWA Menu Sans" (the consoles' in-game menu text) | `ps3kit/runtime/platform/win32_gdi_fonts.inc` | SIL OFL 1.1 | `Lato-OFL-1.1.txt` |
| stb_truetype | `ps3kit/libs/font/stb_truetype.h` | public domain / MIT | in the header |
| SDL2 (not in this repository; you download it, its DLL is copied beside the game) | build dependency | zlib | `SDL2-zlib.txt` |
| FFmpeg (not in this repository; you download a shared LGPL build, its DLLs are copied beside the game) | build dependency | LGPL (the BtbN "lgpl" builds are LGPL-3.0) | `FFmpeg-LGPL-3.0.txt` |
| Python, Pillow (not in this repository; the launcher runs on them) | run-time dependency | PSF / HPND | python.org, python-pillow.org |
