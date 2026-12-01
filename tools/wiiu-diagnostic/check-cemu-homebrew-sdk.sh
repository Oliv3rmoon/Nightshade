#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

if [[ $# != 7 ]]; then
    printf 'Usage: %s SOURCE_ARCHIVES PACBREW_PREFIX ZLIB_PREFIX PS5_SDK PIE_SCRIPT PRISM_RPX NEW_OUTPUT\n' "$0" >&2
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

elf="$out/cemu-homebrew-sdk.elf"
ld.lld-18 -pie -e main --no-dynamic-linker --gc-sections -z defs -z noexecstack \
    -T "$pie" -T "$script_dir/../unwind.ld" -L "$sdk/target/lib" -o "$elf" \
    "${native_objects[@]}" "$zlib/lib/libz.a" --as-needed \
    --start-group -lSceLibcInternal -lkernel -lc -lc++ -lc++abi -lunwind --end-group
llvm-readelf-18 --file-header --program-headers --dynamic --wide "$elf" > "$out/sdk-elf.txt"
llvm-nm-18 --defined-only --demangle "$elf" > "$out/sdk-defined-symbols.txt"
for symbol in 'RPLLoader_LoadFromMemory(' 'RPLLoader_Link()' 'PPCInterpreterSlim_executeInstruction(' \
              'coreinit::OSScreenPutFontEx(' 'coreinit::OSScreenFlipBuffersEx('; do
    grep -Fq "$symbol" "$out/sdk-defined-symbols.txt"
done
if grep -Eq 'PPCRecompiler_|BackendX64' "$out/sdk-defined-symbols.txt"; then
    printf 'Unexpected recompiler symbol in the SDK diagnostic\n' >&2
    exit 1
fi
sha256sum "$elf"
"${CXX:-clang++-18}" -Wl,--gc-sections "${host_objects[@]}" -lz -o "$out/cemu-homebrew-host"
timeout 30 "$out/cemu-homebrew-host" "$fixture"
