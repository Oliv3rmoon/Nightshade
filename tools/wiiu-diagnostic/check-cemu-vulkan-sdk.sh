#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

if [[ $# != 9 ]]; then
    printf 'Usage: %s SOURCE_ARCHIVES PACBREW_PREFIX PS5_SDK PIE_SCRIPT RADV_TOOLS RADV_SDK ISOLATED_RADV GL_SDK NEW_OUTPUT\n' "$0" >&2
    exit 2
fi
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
archives=$(realpath "$1")
deps=$(realpath "$2")
sdk=$(realpath "$3")
pie=$(realpath "$4")
radv_tools=$(realpath "$5")
radv_sdk=$(realpath "$6")
isolated=$(realpath "$7")
gl=$(realpath "$8")
out=$(realpath -m "$9")
[[ -f "$sdk/target/lib/libSceLibcInternal.so" && -f "$pie" && ! -e "$out" ]]
[[ -f "$deps/include/fmt/core.h" && -f "$deps/include/glm/glm.hpp" ]]

# Keep the PS5 diagnostic tied to the same Cemu/dependency closure as the interpreter check.
(
    cd "$archives"
    sha256sum --check --strict <<'SUMS'
3f7477a3add1d1af05847ad0c0cb83539d523c30285ff8020b347581d73c44bb  Cemu-cc6fea125a5d4f559c662d13c5f4af0b6dd0876f.tar.gz
9e6bee9ab529fb2b0733049692d57d10a72202af085e553539a05b4204211a6f  boost-1.90.0-b2-nodocs.tar.xz
0318fab04bf8b81a4f6920f005985cfbbf68f18d822ccd954ae0ad32214dc5b4  Vulkan-Headers-01393c3df0e5285b54ee6527466513f9e614be94.tar.gz
fc2f2f72e18a680b9ba141194ff5b35c940a11e58784d5d22aac7c8d7224592b  imgui-f65bcf481ab34cd07d3909aab1479f409fa79f2f.tar.gz
46a05bba7675a3ab1912a0908183b9eee8daa06bb8047943bac54a6f0de2cfce  glslang-1062752a891c95b2bfeed9e356562d88f9df84ac.tar.gz
655ade57fa703fb421c2eb9a0113b5064bddb145d415dd1f88c79353d90d511a  pugixml-1.15.tar.gz
SUMS
)
radv="$isolated/libvulkan_radeon.ps5.a"
archive_hash=$(python3 - "$isolated/manifest.json" <<'PY'
import json
import re
import sys
from pathlib import Path

manifest = json.loads(Path(sys.argv[1]).read_text())
digest = manifest.get('isolated_sha256', '')
if not re.fullmatch('[0-9a-f]{64}', digest):
    raise SystemExit('Invalid isolated Vulkan archive manifest')
print(digest)
PY
)
printf '%s  %s\n' \
    "$archive_hash" "$radv" \
    efef0a82c7ba4ffd97c225f6969a31bc550938689b03e9fafe2cf69734e8d7c9 "$radv_tools/tools/radv-link.sh" \
    0f66caa8ac516f71e5fbb88bb70d7adf3a8fa47896328253da2dba96e7fecaf7 "$gl/lib/libSceAgc.so" \
    | sha256sum --check --strict

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir "$out"
for archive in Cemu-cc6fea125a5d4f559c662d13c5f4af0b6dd0876f Vulkan-Headers-01393c3df0e5285b54ee6527466513f9e614be94 \
    imgui-f65bcf481ab34cd07d3909aab1479f409fa79f2f glslang-1062752a891c95b2bfeed9e356562d88f9df84ac pugixml-1.15; do
    tar -xf "$archives/$archive.tar.gz" -C "$work"
done
tar -xf "$archives/boost-1.90.0-b2-nodocs.tar.xz" -C "$work" boost-1.90.0/boost
cemu="$work/Cemu-cc6fea125a5d4f559c662d13c5f4af0b6dd0876f"
src="$cemu/src"
video="$src/Cafe/HW/Latte/Renderer/Vulkan"
git -C "$cemu" apply --unidiff-zero "$script_dir/cemu-ps5-interpreter.patch"
git -C "$cemu" apply --unidiff-zero "$script_dir/cemu-ps5-vulkan.patch"

common=(-std=c++23 -O2 -DNDEBUG -ffunction-sections -fdata-sections
    -DCEMU_PS5=1 -DVK_NO_PROTOTYPES=1 -DENABLE_VULKAN=1
    -DEMULATOR_VERSION_MAJOR=0 -DEMULATOR_VERSION_MINOR=0 -DEMULATOR_VERSION_PATCH=0
    -isystem "$work/boost-1.90.0" -isystem "$deps/include"
    -isystem "$work/Vulkan-Headers-01393c3df0e5285b54ee6527466513f9e614be94/include"
    -isystem "$work/imgui-f65bcf481ab34cd07d3909aab1479f409fa79f2f"
    -isystem "$work/glslang-1062752a891c95b2bfeed9e356562d88f9df84ac" -isystem "$work/pugixml-1.15/src"
    -I "$src" -I "$src/gui/interface" -include "$src/Common/precompiled.h")
native=(--target=x86_64-sie-ps5 -isysroot "$sdk" -isystem "$sdk/target/include/c++/v1"
    -isystem "$sdk/target/include" -fPIC -fno-stack-protector -fno-plt -femulated-tls
    -fvisibility-nodllstorageclass=default -fexceptions -fcxx-exceptions -march=znver2)
provider="$script_dir/cemu-vulkan-provider.cpp"
check="$script_dir/check-cemu-vulkan.cpp"
# Run the same Cemu global/instance/device dispatch code against a real Linux ICD.
clang++-18 "${common[@]}" -Wl,--gc-sections "$video/VulkanAPI.cpp" "$provider" "$check" \
    -l:libvulkan_lvp.so -o "$out/cemu-vulkan-host"
LP_NUM_THREADS=2 "$out/cemu-vulkan-host"

native_objects=()
for source in "$video/VulkanAPI.cpp" "$video/VulkanRenderer.cpp" "$provider" \
    "$script_dir/cemu-vulkan-display.cpp" "$check"; do
    printf 'Building %s with the PS5 SDK\n' "${source##*/}"
    object="$out/${source##*/}.o"
    clang++-18 "${native[@]}" "${common[@]}" -c "$source" -o "$object"
    native_objects+=("$object")
done

# The stock driver facade declares the graphics driver module imports at link time.
clang-18 --target=x86_64-sie-ps5 -isysroot "$sdk" -isystem "$sdk/target/include" -fPIC \
    -fvisibility-nodllstorageclass=default -c "$script_dir/../stubs/libSceAgcDriver.c" -o "$work/libSceAgcDriver.o"
ld.lld-18 --shared -soname libSceAgcDriver.prx -o "$work/libSceAgcDriver.so" "$work/libSceAgcDriver.o"
export PS5_CLANG=clang-18
source "$radv_tools/tools/radv-link.sh"
radv_link_recipe "$out" "$radv_sdk" "$radv"
elf="$out/cemu-vulkan-sdk.elf"
ld.lld-18 -pie -e main --no-dynamic-linker --gc-sections -z defs -z noexecstack \
    -T "$pie" -T "$script_dir/../unwind.ld" -L "$sdk/target/lib" -o "$elf" \
    "${radv_link_flags[@]}" "${native_objects[@]}" "${radv_link_inputs[@]}" \
    --as-needed -lSceLibcInternal -lkernel -lSceVideoOut -lSceGnmDriver -lSceSystemService \
    "$gl/lib/libSceAgc.so" "$work/libSceAgcDriver.so" -lc
llvm-readelf-18 --file-header --program-headers --dynamic --wide "$elf" > "$out/sdk-elf.txt"
llvm-nm-18 --defined-only --demangle "$elf" > "$out/sdk-defined-symbols.txt"
for symbol in 'InitializeGlobalVulkan()' 'InitializeDeviceVulkan(' 'VulkanRenderer::CreateFramebufferSurface(' \
    'PS5_CreateDisplaySurface(' 'vk_icdGetInstanceProcAddr'; do
    grep -Fq "$symbol" "$out/sdk-defined-symbols.txt"
done
sha256sum "$elf"
printf 'PASS: the PS5 SDK linked Cemu Vulkan dispatch, renderer VideoOut entry, and image readback with the native driver\n'
