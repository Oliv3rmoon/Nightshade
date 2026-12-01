#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

if [[ $# != 7 && $# != 11 ]]; then
    printf 'Usage: %s SOURCE_ARCHIVES PACBREW_PREFIX ZLIB_PREFIX PS5_SDK PIE_SCRIPT PRISM_RPX NEW_OUTPUT [RADV_TOOLS RADV_SDK ISOLATED_RADV GL_SDK]\n' "$0" >&2
    exit 2
fi
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
archives=$(realpath "$1")
deps=$(realpath "$2")
zlib=$(realpath "$3")
sdk=$(realpath "$4")
pie=$(realpath "$5")
fixture=$(realpath "$6")
out=$(realpath -m "$7")
video=0
if [[ $# == 11 ]]; then
    video=1
    radv_tools=$(realpath "$8")
    radv_sdk=$(realpath "$9")
    isolated=$(realpath "${10}")
    gl=$(realpath "${11}")
    radv="$isolated/libvulkan_radeon.ps5.a"
    archive_hash=$(python3 - "$isolated/manifest.json" <<'PY'
import json
import re
import sys
from pathlib import Path

digest = json.loads(Path(sys.argv[1]).read_text()).get("isolated_sha256", "")
if not re.fullmatch(r"[0-9a-f]{64}", digest):
    raise SystemExit("Invalid isolated Vulkan archive manifest")
print(digest)
PY
    )
    printf '%s  %s\n' \
        "$archive_hash" "$radv" \
        efef0a82c7ba4ffd97c225f6969a31bc550938689b03e9fafe2cf69734e8d7c9 "$radv_tools/tools/radv-link.sh" \
        0f66caa8ac516f71e5fbb88bb70d7adf3a8fa47896328253da2dba96e7fecaf7 "$gl/lib/libSceAgc.so" \
        fc2f2f72e18a680b9ba141194ff5b35c940a11e58784d5d22aac7c8d7224592b "$archives/imgui-f65bcf481ab34cd07d3909aab1479f409fa79f2f.tar.gz" \
        46a05bba7675a3ab1912a0908183b9eee8daa06bb8047943bac54a6f0de2cfce "$archives/glslang-1062752a891c95b2bfeed9e356562d88f9df84ac.tar.gz" \
        | sha256sum --check --strict
fi
[[ -f "$sdk/target/lib/libSceLibcInternal.so" && -f "$pie" && ! -e "$out" ]]
[[ -f "$deps/include/fmt/core.h" && -f "$deps/include/glm/glm.hpp" &&
   -f "$zlib/include/zlib.h" && -f "$zlib/lib/libz.a" ]]

cemu_id=cc6fea125a5d4f559c662d13c5f4af0b6dd0876f
vulkan_id=01393c3df0e5285b54ee6527466513f9e614be94
printf '%s  %s\n' \
    3f7477a3add1d1af05847ad0c0cb83539d523c30285ff8020b347581d73c44bb "$archives/Cemu-$cemu_id.tar.gz" \
    9e6bee9ab529fb2b0733049692d57d10a72202af085e553539a05b4204211a6f "$archives/boost-1.90.0-b2-nodocs.tar.xz" \
    0318fab04bf8b81a4f6920f005985cfbbf68f18d822ccd954ae0ad32214dc5b4 "$archives/Vulkan-Headers-$vulkan_id.tar.gz" \
    655ade57fa703fb421c2eb9a0113b5064bddb145d415dd1f88c79353d90d511a "$archives/pugixml-1.15.tar.gz" \
    24839d6a8eb02062704fb167bf786c78a524655628f3af3a5ff52988311e1220 "$fixture" \
    | sha256sum -c -

sources=$(mktemp -d)
trap 'rm -rf -- "$sources"' EXIT
mkdir "$out"
tar -xf "$archives/Cemu-$cemu_id.tar.gz" -C "$sources"
tar -xf "$archives/boost-1.90.0-b2-nodocs.tar.xz" -C "$sources" boost-1.90.0/boost
tar -xf "$archives/Vulkan-Headers-$vulkan_id.tar.gz" -C "$sources"
tar -xf "$archives/pugixml-1.15.tar.gz" -C "$sources"
cemu="$sources/Cemu-$cemu_id"
src="$cemu/src"
git -C "$cemu" apply --unidiff-zero "$script_dir/cemu-ps5-interpreter.patch"
git -C "$cemu" apply --unidiff-zero "$script_dir/cemu-homebrew-check.patch"

common=(-std=c++23 -O2 -DNDEBUG -fPIC -ffunction-sections -fdata-sections
    -DCEMU_PS5=1 -DENABLE_VULKAN=1 -DVK_NO_PROTOTYPES=1
    -DNIGHTSHADE_CEMU_INTERPRETER_ONLY=1 -DNIGHTSHADE_CEMU_HOMEBREW_CHECK=1
    -isystem "$sources/boost-1.90.0" -isystem "$deps/include"
    -isystem "$sources/Vulkan-Headers-$vulkan_id/include" -isystem "$sources/pugixml-1.15/src"
    -I "$src" -include "$src/Common/precompiled.h")
native=(--target=x86_64-sie-ps5 -isysroot "$sdk"
    -isystem "$sdk/target/include/c++/v1" -isystem "$sdk/target/include"
    -fno-stack-protector -fno-plt -fvisibility-nodllstorageclass=default
    -fexceptions -fcxx-exceptions -march=znver2)
files=("$src/Cafe/HW/Espresso/Interpreter"/PPCInterpreter{Main,FPU,Impl,OPC,HLE,PS}.cpp
    "$src/Cafe/OS/"{RPL/rpl,RPL/rpl_symbol_storage,common/OSCommon,libs/coreinit/coreinit_OSScreen}.cpp
    "$src/util/crypto/crc32.cpp" "$script_dir/check-cemu-homebrew.cpp")
host_libs=(-lz)
radv_link_flags=()
radv_link_inputs=()
video_libs=()
if (( video )); then
    tar -xf "$archives/imgui-f65bcf481ab34cd07d3909aab1479f409fa79f2f.tar.gz" -C "$sources"
    tar -xf "$archives/glslang-1062752a891c95b2bfeed9e356562d88f9df84ac.tar.gz" -C "$sources"
    git -C "$cemu" apply --unidiff-zero "$script_dir/cemu-ps5-vulkan.patch"
    common+=(-DNIGHTSHADE_CEMU_GUEST_VIDEO=1 -DEMULATOR_VERSION_MAJOR=0 -DEMULATOR_VERSION_MINOR=0 -DEMULATOR_VERSION_PATCH=0
        -isystem "$sources/imgui-f65bcf481ab34cd07d3909aab1479f409fa79f2f"
        -isystem "$sources/glslang-1062752a891c95b2bfeed9e356562d88f9df84ac" -I "$src/gui/interface")
    files+=("$src/Cafe/HW/Latte/Renderer/Vulkan/VulkanAPI.cpp"
        "$script_dir/cemu-vulkan-provider.cpp" "$script_dir/cemu-guest-video.cpp")
    host_libs+=(-l:libvulkan_lvp.so)
fi
sha="$script_dir/../../headless/update_check/self_update_sha256.c"
native_objects=("$out/sha256.o")
host_objects=("$out/sha256-host.o")
clang-18 "${native[@]}" -std=c11 -O2 -c "$sha" -o "${native_objects[0]}"
cc -std=c11 -O2 -c "$sha" -o "${host_objects[0]}"
for source in "${files[@]}"; do
    name=${source##*/}
    clang++-18 "${native[@]}" "${common[@]}" -isystem "$zlib/include" -c "$source" -o "$out/$name.o"
    "${CXX:-clang++-18}" "${common[@]}" -c "$source" -o "$out/$name.host.o"
    native_objects+=("$out/$name.o")
    host_objects+=("$out/$name.host.o")
done
if (( video )); then
    for source in "$src/Cafe/HW/Latte/Renderer/Vulkan/VulkanRenderer.cpp" "$script_dir/cemu-vulkan-display.cpp"; do
        object="$out/${source##*/}.o"
        clang++-18 "${native[@]}" "${common[@]}" -c "$source" -o "$object"
        native_objects+=("$object")
    done
    clang-18 "${native[@]}" -c "$script_dir/../stubs/libSceAgcDriver.c" -o "$sources/libSceAgcDriver.o"
    ld.lld-18 --shared -soname libSceAgcDriver.prx -o "$sources/libSceAgcDriver.so" "$sources/libSceAgcDriver.o"
    export PS5_CLANG=clang-18
    source "$radv_tools/tools/radv-link.sh"
    radv_link_recipe "$out" "$radv_sdk" "$radv"
    video_libs+=(-lSceVideoOut -lSceGnmDriver -lSceSystemService "$gl/lib/libSceAgc.so" "$sources/libSceAgcDriver.so")
fi

elf="$out/cemu-homebrew-sdk.elf"
ld.lld-18 -pie -e main --no-dynamic-linker --gc-sections -z defs -z noexecstack \
    -T "$pie" -T "$script_dir/../unwind.ld" -L "$sdk/target/lib" -o "$elf" \
    "${radv_link_flags[@]}" "${native_objects[@]}" "$zlib/lib/libz.a" "${radv_link_inputs[@]}" --as-needed \
    --start-group -lSceLibcInternal -lkernel "${video_libs[@]}" -lc -lc++ -lc++abi -lunwind --end-group
llvm-readelf-18 --file-header --program-headers --dynamic --wide "$elf" > "$out/sdk-elf.txt"
llvm-nm-18 --defined-only --demangle "$elf" > "$out/sdk-defined-symbols.txt"
for symbol in 'RPLLoader_LoadFromMemory(' 'RPLLoader_Link()' 'PPCInterpreterSlim_executeInstruction(' \
              'coreinit::OSScreenPutFontEx(' 'coreinit::OSScreenFlipBuffersEx('; do
    grep -Fq "$symbol" "$out/sdk-defined-symbols.txt"
done
if (( video )); then
    for symbol in 'Nightshade::WiiU::GuestVideo::Submit(' 'VulkanRenderer::CreateFramebufferSurface(' \
                  'PS5_CreateDisplaySurface(' 'vk_icdGetInstanceProcAddr'; do
        grep -Fq "$symbol" "$out/sdk-defined-symbols.txt"
    done
fi
if grep -Eq 'PPCRecompiler_|BackendX64' "$out/sdk-defined-symbols.txt"; then
    printf 'Unexpected recompiler symbol in the SDK diagnostic\n' >&2
    exit 1
fi
sha256sum "$elf"
"${CXX:-clang++-18}" -Wl,--gc-sections "${host_objects[@]}" "${host_libs[@]}" -o "$out/cemu-homebrew-host"
LP_NUM_THREADS=2 timeout 30 "$out/cemu-homebrew-host" "$fixture"
