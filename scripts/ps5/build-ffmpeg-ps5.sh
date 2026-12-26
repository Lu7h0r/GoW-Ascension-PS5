#!/usr/bin/env bash
# FFmpeg 7.1.1 for the PS5 title: static libavcodec + libavutil with the decoders the game's movies and
# sounds need (cellVdec: H.264 and MPEG-2 video; cellAdec: ATRAC3/ATRAC3plus, AAC, MP3, AC3, PCM), into
# ~/ps5-build/ffmpeg-ps5/{include,lib}. The source is the tarball the RPCS3 PS4 port's build already has
# (~/rpcs3-build/src/deps), so nothing is downloaded. WSL:
#
#   source ~/ps5-build/env.sh; bash scripts/ps5/build-ffmpeg-ps5.sh
#
# The payload SDK's compiler driver compiles and links configure's test programs (as payloads); the
# libraries' objects get the same flags as the title's own code (-femulated-tls, IEEE denormals).
set -euo pipefail
[ -n "${PS5_PAYLOAD_SDK:-}" ] || { echo "source ~/ps5-build/env.sh first" >&2; exit 2; }
B=~/ps5-build
TARBALL="${FFMPEG_TARBALL:-$HOME/rpcs3-build/src/deps/ffmpeg-7.1.1.tar.xz}"
SRC="$B/ffmpeg-7.1.1"
OUT="$B/ffmpeg-ps5"
WORK="$B/build/ffmpeg"
JOBS="${JOBS:-12}"
[ -f "$TARBALL" ] || { echo "no $TARBALL (set FFMPEG_TARBALL)" >&2; exit 2; }
if [ ! -f "$SRC/configure" ]; then
    rm -rf "$SRC.tmp"
    mkdir -p "$SRC.tmp"
    tar -xJf "$TARBALL" -C "$SRC.tmp" --strip-components=1
    mv "$SRC.tmp" "$SRC"
fi
SDKBIN="$PS5_PAYLOAD_SDK/bin"
rm -rf "$WORK"
mkdir -p "$WORK" "$OUT"
cd "$WORK"
"$SRC/configure" --prefix="$OUT" \
    --enable-cross-compile --target-os=freebsd --arch=x86_64 --cpu=znver2 \
    --cc="$SDKBIN/prospero-clang" --cxx="$SDKBIN/prospero-clang++" --ld="$SDKBIN/prospero-clang" \
    --ar=llvm-ar-22 --ranlib=llvm-ranlib-22 --nm=llvm-nm-22 --strip=llvm-strip-22 --pkg-config=false \
    --enable-static --disable-shared --enable-pic \
    --disable-programs --disable-doc --disable-network --disable-autodetect --disable-iconv --disable-debug \
    --x86asmexe=nasm \
    --disable-everything --enable-avcodec --enable-avutil \
    --disable-avformat --disable-avdevice --disable-avfilter --disable-swscale --disable-swresample \
    --enable-decoder='h264,mpeg2video,mpeg1video,mpeg4,atrac3,atrac3al,atrac3p,atrac3pal,aac,aac_latm,mp1,mp2,mp3,mp3float,ac3,eac3' \
    --enable-decoder='pcm_s16le,pcm_s16be,pcm_s24le,pcm_f32le,pcm_bluray,pcm_dvd,adpcm_ima_wav' \
    --enable-parser='h264,mpeg4video,mpegvideo,mpegaudio,aac,aac_latm,ac3' \
    --enable-bsf='h264_mp4toannexb' \
    --extra-cflags='-O2' \
    > "$WORK/configure.log" 2>&1 || { tail -40 "$WORK/configure.log"; tail -60 "$WORK/ffbuild/config.log" 2>/dev/null; exit 1; }
grep -E "^(threading support|CPU|ARCH|C compiler)" "$WORK/configure.log" | head -5 || true
make -j "$JOBS" > "$WORK/build.log" 2>&1 || { grep -E "error|Error" "$WORK/build.log" | head -30; exit 1; }
make install > "$WORK/install.log" 2>&1
ls -la "$OUT/lib"/*.a
