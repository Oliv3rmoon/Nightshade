#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

if [[ $# != 7 ]]; then
    printf 'Usage: %s CEMU_TAR BOOST_TAR VULKAN_TAR PACBREW_PREFIX PS5_SDK PIE_SCRIPT NEW_OUTPUT\n' "$0" >&2
    exit 2
fi
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
cemu_archive=$(realpath "$1")
boost_archive=$(realpath "$2")
vulkan_archive=$(realpath "$3")
deps=$(realpath "$4")
sdk=$(realpath "$5")
pie=$(realpath "$6")
out=$(realpath -m "$7")
[[ -f "$sdk/target/lib/libSceLibcInternal.so" && -f "$pie" && ! -e "$out" ]]
[[ -f "$deps/include/fmt/core.h" && -f "$deps/include/glm/glm.hpp" ]]

printf '%s  %s\n' \
    3f7477a3add1d1af05847ad0c0cb83539d523c30285ff8020b347581d73c44bb "$cemu_archive" \
    9e6bee9ab529fb2b0733049692d57d10a72202af085e553539a05b4204211a6f "$boost_archive" \
    0318fab04bf8b81a4f6920f005985cfbbf68f18d822ccd954ae0ad32214dc5b4 "$vulkan_archive" \
    | sha256sum -c -

sources=$(mktemp -d)
trap 'rm -rf -- "$sources"' EXIT
mkdir "$out"
tar -xf "$cemu_archive" -C "$sources"
tar -xf "$boost_archive" -C "$sources" boost-1.90.0/boost
tar -xf "$vulkan_archive" -C "$sources"
cemu="$sources/Cemu-cc6fea125a5d4f559c662d13c5f4af0b6dd0876f"
src="$cemu/src"
interp="$src/Cafe/HW/Espresso/Interpreter"
git -C "$cemu" apply --unidiff-zero "$script_dir/cemu-ps5-interpreter.patch"

flags=(-std=c++23 -O2 -DNDEBUG -fPIC -ffunction-sections -fdata-sections
    -DCEMU_PS5=1 -DENABLE_VULKAN=1 -DVK_NO_PROTOTYPES=1 -DNIGHTSHADE_CEMU_INTERPRETER_ONLY=1
    -isystem "$sources/boost-1.90.0" -isystem "$deps/include"
    -isystem "$sources/Vulkan-Headers-01393c3df0e5285b54ee6527466513f9e614be94/include"
    -I "$src" -include "$src/Common/precompiled.h")
sdk_flags=(--target=x86_64-sie-ps5 -isysroot "$sdk"
    -isystem "$sdk/target/include/c++/v1" -isystem "$sdk/target/include"
    -fno-stack-protector -fno-plt -femulated-tls -fvisibility-nodllstorageclass=default
    -fexceptions -fcxx-exceptions -march=znver2)
check="$script_dir/check-cemu-interpreter.cpp"
for source in "$interp"/PPCInterpreter{Main,FPU,Impl,OPC,HLE,PS}.cpp "$src/config/ActiveSettings.cpp" "$check"; do
    printf 'Building %s with the PS5 SDK\n' "${source##*/}"
    clang++-18 "${sdk_flags[@]}" "${flags[@]}" -c "$source" -o "$out/${source##*/}.o"
done

elf="$out/cemu-interpreter-sdk.elf"
ld.lld-18 -pie -e main --no-dynamic-linker --gc-sections -z defs -z noexecstack \
    -T "$pie" -T "$script_dir/../unwind.ld" -L "$sdk/target/lib" -o "$elf" \
    "$out/check-cemu-interpreter.cpp.o" "$out"/PPCInterpreter{Main,FPU,PS}.cpp.o "$out/ActiveSettings.cpp.o" \
    --as-needed --start-group -lSceLibcInternal -lkernel -lc -lc++ -lc++abi -lunwind --end-group
llvm-readelf-18 --file-header --program-headers --dynamic --wide "$elf" > "$out/sdk-elf.txt"
llvm-nm-18 --defined-only --demangle "$elf" > "$out/sdk-defined-symbols.txt"
for symbol in 'ActiveSettings::GetCPUMode(' 'PPCInterpreter_FADD(' 'PPCInterpreter_PS_ADD(' 'PPCInterpreter_nextInstruction('; do
    grep -Fq "$symbol" "$out/sdk-defined-symbols.txt"
done
if grep -Eq 'PPCRecompiler_|BackendX64' "$out/sdk-defined-symbols.txt"; then
    printf 'Unexpected recompiler symbol in the SDK diagnostic\n' >&2
    exit 1
fi
sha256sum "$elf"

clang++-18 "${flags[@]}" -Wl,--gc-sections "$check" "$interp"/PPCInterpreter{Main,FPU,PS}.cpp \
    "$src/config/ActiveSettings.cpp" -o "$out/cemu-interpreter-host"
"$out/cemu-interpreter-host"
printf 'PASS: interpreter selection, single and paired PowerPC addition, and instruction advance\n'
