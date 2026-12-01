#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
[[ $# == 2 ]] || {
    printf 'Usage: %s FFMPEG_N7_1_2_ARCHIVE NEW_PREFIX\n' "$0" >&2
    exit 2
}
repo_tools=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
archive=$(realpath "$1")
prefix=$(realpath -m "$2")
test ! -e "$prefix"
test -d "${PS5_PAYLOAD_SDK:?Set PS5_PAYLOAD_SDK}/target/lib"
jobs=${NIGHTSHADE_VITA_JOBS:-2}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]]
printf '%s  %s\n' \
    8411c45f71d2d61184b11e2a786137044a80d9b979a7e2e8513efc5e716b3360bff4533a13875dd4bca492b97b97f0384f7fb4f3d796802e81981b0857d18a2b \
    "$archive" | sha512sum --check

work_dir=$(mktemp -d)
trap 'rm -rf -- "$work_dir"' EXIT
tar -xf "$archive" -C "$work_dir"
mkdir "$work_dir/bin" "$work_dir/build"
printf '#!/usr/bin/env bash\nexec bash %q "$@"\n' "$repo_tools/ffmpeg-ps5-cc.sh" > "$work_dir/bin/vita-ffmpeg-cc"
printf '#!/bin/sh\nexec ld.lld-18 "$@"\n' > "$work_dir/bin/prospero-lld"
chmod +x "$work_dir/bin/vita-ffmpeg-cc" "$work_dir/bin/prospero-lld"
export PATH="$work_dir/bin:$PATH"
cd "$work_dir/build"
ffmpeg_source="$work_dir/FFmpeg-n7.1.2"
bash "$ffmpeg_source/configure" --prefix="$prefix" \
    --enable-cross-compile --arch=x86_64 --target-os=freebsd \
    --cc=vita-ffmpeg-cc --ld=vita-ffmpeg-cc \
    --ar=llvm-ar-18 --ranlib=llvm-ranlib-18 --nm=llvm-nm-18 \
    --disable-autodetect --disable-everything --disable-programs --disable-doc \
    --disable-avdevice --disable-network --enable-pic --enable-pthreads \
    --disable-x86asm --disable-shared --enable-static \
    --enable-decoder=aac,aac_latm,atrac3,atrac3p,atrac9,mp3,pcm_s16le,pcm_s8,h264,mpeg4,mpeg2video,mjpeg,mjpegb \
    --enable-encoder=pcm_s16le,ffv1,mpeg4,mjpeg \
    --enable-muxer=avi --enable-demuxer=h264,m4v,mp3,mpegvideo,mpegps,mjpeg,mov,avi,aac,pmp,oma,pcm_s16le,pcm_s8,wav \
    --enable-parser=h264,mpeg4video,mpegaudio,mpegvideo,mjpeg,aac,aac_latm \
    --enable-protocol=file --enable-bsf=mjpeg2jpeg
make -j"$jobs"
make install
# Vita3K's AAC translation unit uses the matching private FFCodec layout.
install -m 0644 "$ffmpeg_source/libavcodec/codec_internal.h" config.h "$prefix/include/libavcodec/"
