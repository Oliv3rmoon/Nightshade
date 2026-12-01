#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
[[ $# == 5 ]] || {
    printf 'Usage: %s VITA3K_SOURCE BUILD BRIDGE FFMPEG_PREFIX NATIVE_C_DEPS\n' "$0" >&2
    exit 2
}
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source_dir=$(realpath "$1")
build_dir=$(realpath -m "$2")
bridge_dir=$(realpath "$3")
ffmpeg_dir=$(realpath "$4")
export VITA3K_PS5_C_DEPS
VITA3K_PS5_C_DEPS=$(realpath "$5")
test -d "${PS5_PAYLOAD_SDK:?Set PS5_PAYLOAD_SDK}/target/lib"
jobs=${NIGHTSHADE_VITA_JOBS:-2}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]]

if [[ $(git -C "$source_dir" rev-parse HEAD) != 5ca83a84d636d7f35ea5091763d18e11af914d4d ]]; then
    printf 'Use the pinned Vita3K checkout.\n' >&2
    exit 2
fi
submodules=$(git -C "$source_dir" submodule status --recursive)
if grep -q '^[+-U]' <<< "$submodules"; then
    printf 'Initialize the pinned Vita3K submodules.\n' >&2
    exit 2
fi
git -C "$source_dir" apply --unidiff-zero --reverse --check "$script_dir/../vita3k/vita3k-runtime.patch"
git -C "$source_dir/external/cubeb" apply --reverse --check "$script_dir/../vita3k/cubeb-ps5.patch"
export PKG_CONFIG_LIBDIR="$VITA3K_PS5_C_DEPS/lib/pkgconfig" PKG_CONFIG_PATH=
cmake -S "$source_dir" -B "$build_dir" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$script_dir/vita-ps5.cmake" -DCMAKE_BUILD_TYPE=Release \
    '-DCMAKE_C_FLAGS_RELEASE=-O1 -DNDEBUG' '-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG' \
    -DCMAKE_CXX_SCAN_FOR_MODULES=OFF -DUSE_LTO=NEVER \
    -DVITA3K_FORCE_CUSTOM_BOOST=ON -DBoost_INCLUDE_DIR="$source_dir/external/boost" \
    -DBUILD_LIBRETRO=ON -DUSE_DISCORD_RICH_PRESENCE=OFF -DSDL_TESTS=OFF -DSDL_TEST_LIBRARY=OFF \
    -DSPDLOG_FWRITE_UNLOCKED=OFF \
    -DVITA3K_ENABLE_NIGHTSHADE_INTERPRETER=ON -DVITA3K_NIGHTSHADE_PS5_STATIC=ON \
    -DVITA3K_NIGHTSHADE_BRIDGE_ARCHIVE="$bridge_dir/libnightshade_vita_sdk_probe.a" \
    -DVITA3K_NIGHTSHADE_BRIDGE_INCLUDE_DIR="$bridge_dir" \
    -DVITA3K_NIGHTSHADE_PS5_DEPS="$VITA3K_PS5_C_DEPS" -DVITA3K_NIGHTSHADE_PS5_FFMPEG="$ffmpeg_dir" \
    -DOPENSSL_ROOT_DIR="$VITA3K_PS5_C_DEPS" -DOPENSSL_USE_STATIC_LIBS=ON \
    -DZLIB_ROOT="$VITA3K_PS5_C_DEPS" -DCURL_USE_STATIC_LIBS=ON \
    -DCURL_INCLUDE_DIR="$VITA3K_PS5_C_DEPS/include" \
    -DCURL_LIBRARY="$VITA3K_PS5_C_DEPS/lib/libcurl.a"
cmake --build "$build_dir" --target vita3k_libretro --parallel "$jobs"
