#!/bin/sh
# build_ffmpeg_in.sh -- runs inside the toolchain container (build_ffmpeg.sh).
set -eu
NX=$DEVKITPRO/libnx32
ARCH="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mfloat-abi=softfp -mfpu=neon-fp-armv8 -mtp=soft -fPIE -ftls-model=local-exec"
PREFIX=/work/portlibs32
B=/work/build-ffmpeg/obj
rm -rf "$B" # a fresh configure: objects of an earlier attempt must not mix in
mkdir -p "$B" "$PREFIX"
cd "$B"

# -fno-short-enums: FFmpeg's enums must be int-sized (devkitARM's default is
# short enums; FFmpeg passes AVERROR codes through enum-typed returns, and
# GCC 14 rejects its enum* / int* mixes). The port builds wb_video_ff.c the
# same way; nothing else of ours sees FFmpeg's structs.
#
# configure links small test programs: the same specs as the port (libnx's
# crt0 and newlib), so each probe sees what the real link will.
# NEON first (FFmpeg's ARM assembly: the H.264 decoder's IDCT, motion
# compensation and loop filter, two to three times the C speed on the
# A57; hardware 2026-12-13: without it a third of the intro video's
# pictures came late). Should the toolchain's assembler refuse it, the
# plain C build as before.
configure_ffmpeg() {
  /work/build-ffmpeg/src/configure \
    --prefix="$PREFIX" \
    --enable-cross-compile --cross-prefix=arm-none-eabi- \
    --arch=arm --target-os=none \
    --extra-cflags="$ARCH -fno-short-enums -O2 -ffunction-sections -fdata-sections -D__SWITCH__ -isystem $NX/include" \
    --extra-ldflags="$ARCH -Wl,-z,notext -specs=$NX/switch32.specs -L$NX/lib" \
    --extra-libs="-lnx -lm" \
    --enable-static --disable-shared \
    --disable-autodetect --disable-everything \
    --disable-programs --disable-doc --disable-debug \
    --disable-network --disable-avdevice --disable-swscale --disable-swresample \
    --disable-postproc --disable-avfilter \
    --disable-runtime-cpudetect --disable-pthreads \
    --enable-protocol=file \
    --enable-demuxer=mov \
    --enable-decoder=h264,mpeg4,aac \
    --enable-parser=h264,mpeg4video,aac \
    "$@"
}

KIND=neon
if ! { configure_ffmpeg --enable-asm --enable-neon --disable-thumb && make -j"$(nproc)"; }; then
  echo "build_ffmpeg_in.sh: the NEON build failed; building without assembly" >&2
  KIND=c
  rm -rf "$B"; mkdir -p "$B"; cd "$B"
  configure_ffmpeg --disable-asm
  make -j"$(nproc)"
fi
make install
echo "$KIND" > "$PREFIX/lib/.ffmpeg-build"
echo "build_ffmpeg_in.sh: installed into portlibs32/, $KIND ($(ls "$PREFIX"/lib/libav*.a | tr '\n' ' '))"
