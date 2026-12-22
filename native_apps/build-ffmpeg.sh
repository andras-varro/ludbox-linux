#!/bin/bash
# Cross-compile FFmpeg 6.1.2 for the device's soft-float userspace: static libavformat,
# libavcodec, libswscale and libavutil plus their headers, to LINK against.  Nothing
# built here is deployed; it is a build-time dependency only.
#
# Usage:
#   ./build-ffmpeg.sh            # build into arm-deps-softfp/ unless already there
#   ./build-ffmpeg.sh --force    # rebuild from scratch
#   ./build-ffmpeg.sh --prefix   # print the sysroot path, build nothing
#
# Output: arm-deps-softfp/usr/include/lib{avformat,avcodec,swscale,avutil}/*.h
#         arm-deps-softfp/usr/lib/lib{avformat,avcodec,swscale,avutil}.a
# Callers compile with -I<prefix>/usr/include and link the .a files in that order
# (avformat avcodec swscale avutil) followed by -lm.
#
# Why static: there is no libav*.so to upload, version or keep in step on the device,
# and the root filesystem ships none.  FFmpeg is LGPL-2.1-or-later; static linking
# satisfies the relinking obligation because the application's complete source (this
# repository) is public, so anyone can rebuild and relink the binary.  The configure
# line below enables no GPL and no nonfree component (no --enable-gpl, --enable-nonfree,
# --enable-version3).
#
# Trimmed to what the Ludkino software video path decodes: an MPEG program stream
# (mpegps demuxer) carrying MPEG-1 video and MP2 audio.  The application supplies its own
# AVIOContext, so no protocol is built.  Soft-float only, and NEON on, VFPv3 off, as the
# rest of native_apps is built; the RW20's Cortex-A8 has no hardware integer divide, and
# check-arm-safe.sh on the linked binary is what proves none got in.
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PREFIX="$SCRIPT_DIR/arm-deps-softfp"

FFMPEG_VER=6.1.2
FFMPEG_TARBALL="ffmpeg-$FFMPEG_VER.tar.xz"
FFMPEG_URL="https://ffmpeg.org/releases/$FFMPEG_TARBALL"
FFMPEG_SHA256=3b624649725ecdc565c903ca6643d41f33bd49239922e45c9b1442c63dca4e38

TC=arm-linux-gnueabi
ARMFLAGS="-march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp"
FFMPEG_LIBS="libavformat libavcodec libswscale libavutil"

case "${1:-}" in
    --prefix) echo "$PREFIX"; exit 0 ;;
    --force)
        for l in $FFMPEG_LIBS; do rm -rf "${PREFIX:?}/usr/lib/$l.a" "${PREFIX:?}/usr/include/$l"; done ;;
    "") ;;
    *) echo "Usage: $0 [--force | --prefix]"; exit 1 ;;
esac

# The artifacts, not a stamp: a half-finished install leaves no libavutil.a.
have_all() {
    for l in $FFMPEG_LIBS; do
        [ -f "$PREFIX/usr/lib/$l.a" ] && [ -d "$PREFIX/usr/include/$l" ] || return 1
    done
}
if have_all; then
    echo "FFmpeg $FFMPEG_VER already built ($PREFIX/usr/lib/libavcodec.a)"
    exit 0
fi

if ! command -v "$TC-gcc" >/dev/null 2>&1; then
    echo "$TC-gcc not found. Install every host prerequisite with setup-build-env.sh, at the repo root."
    exit 1
fi

# The tarball is cached beside the output, so a --force rebuild needs no network.
mkdir -p "$PREFIX/src"
if [ ! -f "$PREFIX/src/$FFMPEG_TARBALL" ]; then
    echo "Downloading $FFMPEG_URL"
    wget -q -O "$PREFIX/src/$FFMPEG_TARBALL.part" "$FFMPEG_URL"
    mv "$PREFIX/src/$FFMPEG_TARBALL.part" "$PREFIX/src/$FFMPEG_TARBALL"
fi
echo "$FFMPEG_SHA256  $PREFIX/src/$FFMPEG_TARBALL" | sha256sum -c --quiet - || {
    echo "SHA-256 mismatch on $PREFIX/src/$FFMPEG_TARBALL — delete it and rerun"
    exit 1
}

# Build on the Linux side: a configure + make over /mnt/c DrvFs is several times slower.
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/ffmpeg-build.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
LOG="$BUILD_DIR/build.log"
tar xJf "$PREFIX/src/$FFMPEG_TARBALL" -C "$BUILD_DIR"
cd "$BUILD_DIR/ffmpeg-$FFMPEG_VER"

echo "Building FFmpeg $FFMPEG_VER for $TC (soft-float)..."
if ! { ./configure --prefix=/usr \
            --enable-cross-compile --cross-prefix="$TC-" --arch=arm --cpu=cortex-a8 --target-os=linux \
            --extra-cflags="$ARMFLAGS" \
            --enable-static --disable-shared --disable-programs --disable-doc \
            --disable-everything --disable-network --disable-autodetect --disable-iconv \
            --disable-avdevice --disable-avfilter --disable-swresample --disable-postproc \
            --enable-avformat --enable-avcodec --enable-swscale --enable-avutil \
            --enable-decoder=mpeg1video,mp2 --enable-parser=mpegvideo,mpegaudio \
            --enable-demuxer=mpegps --enable-neon --disable-vfpv3 \
       && make -j"$(nproc)" \
       && make install DESTDIR="$PREFIX"; } >"$LOG" 2>&1; then
    tail -30 "$LOG"
    echo "FFmpeg build FAILED — the tail of the log is above"
    trap - EXIT
    echo "Build tree kept: $BUILD_DIR"
    exit 1
fi

# `file` says "ARM, EABI5" for hard-float too; a hard-float object carries Tag_ABI_VFP_args.
for l in $FFMPEG_LIBS; do
    if "$TC-readelf" -A "$PREFIX/usr/lib/$l.a" 2>/dev/null | grep -q 'Tag_ABI_VFP_args'; then
        echo "Built $l.a is hard-float; the device cannot link it"
        exit 1
    fi
done
have_all || { echo "FFmpeg install is missing a library or header directory"; exit 1; }
echo "FFmpeg $FFMPEG_VER installed to $PREFIX/usr"
