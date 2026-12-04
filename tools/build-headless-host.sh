#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"
mkdir -p .local build/headless-host build/fixture
bash tools/build-core-fixture.sh
# Thousands of dependency files and compiler checks are slow across /mnt/c.
cache_parent="${XDG_CACHE_HOME:-$HOME/.cache}"
if [[ ! -f .local/headless-cache ]] || [[ ! -d "$(cat .local/headless-cache)" ]]; then
    mkdir -p "$cache_parent"
    scratch=$(mktemp -d "$cache_parent/ps5-eden-headless.XXXXXX")
    printf '%s\n' "$root" > "$scratch/owner"
    printf '%s\n' "$scratch" > .local/headless-cache
fi
scratch=$(cat .local/headless-cache)
[[ "$scratch" == "$cache_parent"/ps5-eden-headless.* && "$(cat "$scratch/owner")" == "$root" ]]
eden="$scratch/source"
# As in prepare-build.sh: a tree unpacked from another archive is another Eden revision.
if [[ ! -f "$eden/CMakeLists.txt" || $(cat "$eden/.unpacked-from" 2>/dev/null) != eden-67bada77.tar.gz ]]; then
    python3 - <<'PY'
import hashlib, json, pathlib
p = pathlib.Path('.deps/eden-67bada77.tar.gz')
assert hashlib.sha256(p.read_bytes()).hexdigest() == json.loads(pathlib.Path('UPSTREAM.json').read_text())['archives'][p.name]
PY
    if [[ -d $eden/.cache ]]; then rm -rf "$scratch/source-cache" && mv "$eden/.cache" "$scratch/source-cache"; fi
    rm -rf "$eden"
    mkdir -p "$eden"
    tar -xzf .deps/eden-67bada77.tar.gz --strip-components=1 -C "$eden"
    if [[ -d $scratch/source-cache ]]; then mv "$scratch/source-cache" "$eden/.cache"; fi
    printf '%s\n' eden-67bada77.tar.gz > "$eden/.unpacked-from"
fi
printf '%s\n' '67bada77f8a43a90da2e94e89b8e7da73c256989' > "$eden/GIT-COMMIT"
printf '%s\n' 'ps5-headless' > "$eden/GIT-REFSPEC"
# As in prepare-build.sh, compile the current patch set in the host emulator too. Restore
# every touched file before applying a changed set: later patches can modify earlier ones.
command -v patch >/dev/null || { echo "patch is required (apt install patch)" >&2; exit 1; }
eden_patches=(tools/eden-patches/*.diff)
eden_patch_set=$(cat "${eden_patches[@]}" | sha256sum | cut -d' ' -f1)
if [[ $(cat "$eden/.eden-patches" 2>/dev/null) != "$eden_patch_set" ]]; then
    rm -f "$eden/.eden-patches"
    sed -n 's|^+++ b/||p' "${eden_patches[@]}" | sort -u | sed 's|^|*/|' |
        xargs tar -xzf .deps/eden-67bada77.tar.gz --wildcards --strip-components=1 -C "$eden"
    for eden_patch in "${eden_patches[@]}"; do
        patch -d "$eden" -p1 -N -s < "$eden_patch" || { echo "$eden_patch does not apply to Eden's source" >&2; exit 1; }
    done
    printf '%s\n' "$eden_patch_set" > "$eden/.eden-patches"
fi
# FFmpeg links configure probes through the compiler driver, not raw ld.
# Keep the derivative in our cache and regenerate its Makefile when it changes.
python3 - "$eden" "$scratch/build" <<'PY'
import pathlib, sys
source = pathlib.Path('.deps/mirror-67bada77f8a43a90da2e94e89b8e7da73c256989/externals/ffmpeg/CMakeLists.txt')
text = source.read_text()
for old, new in (
    ('--ld=${CMAKE_LINKER}', '--ld=${CMAKE_C_COMPILER}'),
    ('elseif (NOT (CMAKE_HOST_SYSTEM_PROCESSOR MATCHES CMAKE_SYSTEM_PROCESSOR\n    AND CMAKE_HOST_SYSTEM_NAME MATCHES CMAKE_SYSTEM_NAME))', 'elseif (CMAKE_CROSSCOMPILING)'),
    ('set(FFmpeg_MAKE_ARGS -j${SYSTEM_THREADS})', 'set(FFmpeg_MAKE_ARGS -j6)'),
):
    assert text.count(old) == 1, old
    text = text.replace(old, new)
target = pathlib.Path(sys.argv[1]) / 'externals/ffmpeg/CMakeLists.txt'
if target.read_text() != text:
    target.write_text(text)
    (pathlib.Path(sys.argv[2]) / '_deps/ffmpeg-build/Makefile').unlink(missing_ok=True)
PY
cmake -S "$eden" -B "$scratch/build" -G Ninja \
    -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 \
    -DCMAKE_BUILD_TYPE=Release -DENABLE_LTO=OFF -DCMAKE_EXE_LINKER_FLAGS= -DEDEN_HOST_ASAN=OFF \
    -DCMAKE_PROJECT_yuzu_INCLUDE="$root/headless/inject.cmake" \
    -DENABLE_QT=OFF -DYUZU_CMD=OFF -DYUZU_ROOM=OFF -DYUZU_ROOM_STANDALONE=OFF \
    -DYUZU_TESTS=OFF -DBUILD_TESTING=OFF -DENABLE_OPENGL=OFF -DENABLE_CUBEB=OFF \
    -DENABLE_WEB_SERVICE=OFF -DENABLE_LIBUSB=OFF -DYUZU_CRASH_DUMPS=OFF \
    -DYUZU_USE_EXTERNAL_FFMPEG=ON -DENABLE_WERROR=OFF -Dzstd_FORCE_BUNDLED=ON \
    -DDYNARMIC_ENABLE_NO_EXECUTE_SUPPORT=ON -DDYNARMIC_IGNORE_ASSERTS=OFF \
    -DSDL_UNIX_CONSOLE_BUILD=ON -DSDL_X11=OFF -DSDL_WAYLAND=OFF \
    -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_RENDER=OFF -DSDL_GPU=OFF
python3 -B "$root/headless/check_slab_lifetime.py" \
    "$scratch/build/headless/include/core/hle/kernel/slab_helpers.h" \
    "$scratch/source/src/core/hle/kernel/slab_helpers.h"
cmake --build "$scratch/build" --target eden-headless eden-romfs-check eden-streamed-game-check eden-devices-check eden-scalar-check eden-memory-check eden-ryujinx-check eden-mods-check eden-shader-cache-check eden-settings-check eden-patch-library-check eden-update-check eden-update-files-check eden-profiles-check eden-save-sync-check eden-formats-check -j 6
python3 -B "$root/tools/check-timing-stop.py" "$scratch/build"
python3 -B "$root/tools/check-post-processing-paths.py" "$scratch/build"
# The copy engine's constant fill (Eden patch 13): every patch applies in order, the fill writes
# whole elements, and the patched files compile with this build's commands.
python3 -B "$root/tools/check-dma-fill.py" "$scratch/build"
python3 -B "$root/tools/check-guest-hooks.py"
# ZBIC NSO segments (Switch 22.0.0 and later) as Eden decodes them, on frames made here.
python3 -B "$root/tools/check-zbic.py" "$scratch/source"
# Homebrew and the advanced files started in the emulator and read as the Library does.
python3 -B "$root/tools/check-direct-formats.py"
python3 -B "$root/tools/check-sparse-header.py" "$scratch/build"
python3 -B "$root/tools/check-multiplayer-headers.py" "$scratch/build"
python3 -B "$root/tools/check-heap-growth.py"
python3 -B "$root/tools/check-deps-download.py"
# Transfers of more than 64 MiB staged in pieces, and the caches' staged paths on the pinned source.
python3 -B "$root/tools/check-staging-chunks.py" "$scratch/source"
# Three hours of TOTK and four TOTK sessions that ended, against the heap, the chunker and the
# pressure rules; v1.010.006 as the control.
python3 -B "$root/tools/check-memory-soak.py"
# The shader cache built while a game plays: its shared state, and the Vulkan port that uses it.
python3 -B "$root/tools/check-shader-start.py" "$scratch/source"
python3 -B "$root/tools/check-shader-discovery-scan.py" "$scratch/build/headless/shader_environment.cpp"
# Tears of the Kingdom's asynchronous shaders, the port's rules for a draw whose pipeline is not
# built (Eden PR #4639's small targets, upstream Eden's depth), their counts and SPIR-V hashes.
python3 -B "$root/tools/check-totk-async-shaders.py" "$scratch/source"
python3 -B "$root/tools/check-crash-report.py"
python3 -B "$root/tools/check-stop-limit.py"
python3 -B "$root/tools/check-image-pages.py"
python3 -B "$root/tools/check-guest-headroom.py"
python3 -B "$root/tools/check-guest-span.py" "$scratch/source/src/core/memory.cpp"
# With the source: the Vulkan texture cache's ASTC code as the port writes it (issue 3).
python3 -B "$root/tools/check-astc-policy.py" "$scratch/source"
python3 -B "$root/tools/check-async-lifetimes.py" "$scratch/source"
# An indexed storage image array within what the pipelines bind (Eden patch 12, issue 4).
python3 -B "$root/tools/check-indexed-storage-images.py"
# Storage images must declare the array that the SPIR-V consumer indexes (Eden patch 14).
EDEN_SHADER_BUILD="$scratch/build" python3 -B "$root/tools/check-storage-image-spirv.py"
python3 -B "$root/tools/check-guest-clock.py"
python3 -B "$root/tools/check-guest-idle.py" "$scratch/source/src/core/hle/kernel/physical_core.cpp"
# The freeze watchdog (headless/guest_progress.h): its marks at their sites in the pinned source,
# and a frozen load with its frames still coming named three ways.
python3 -B "$root/tools/check-guest-progress.py" "$scratch/source"
# Tears of the Kingdom's loop at main+0x6E1404 bounded to the 4 floats it copies, its words checked
# with an assembler (and run on AArch64 hosts), and addresses named by module.
python3 -B "$root/tools/check-totk-guard.py" "$scratch/source"
python3 -B "$root/tools/check-ncz.py"
python3 -B "$root/tools/check-gc-scan.py"
python3 -B "$root/tools/check-gc-downloads.py" "$scratch/source"
python3 -B "$root/tools/check-gpu-kind-map.py" "$scratch/source"
"$scratch/build/bin/eden-scalar-check"
"$scratch/build/bin/eden-memory-check"
python3 -B "$root/tools/check-decoder-startup.py"
python3 -B "$root/headless/check_audio_shutdown.py" "$scratch/build/headless/core.cpp" "$scratch/source/src/core/core.cpp"
"$scratch/build/bin/eden-romfs-check"
"$scratch/build/bin/eden-streamed-game-check"
"$scratch/build/bin/eden-ryujinx-check"
"$scratch/build/bin/eden-patch-library-check"
"$scratch/build/bin/eden-update-check"
"$scratch/build/bin/eden-update-files-check"
python3 -B "$root/tools/check-update-helper.py"
python3 -B "$root/tools/check-apps.py"
python3 -B "$root/tools/check-wallpapers.py"
python3 -B "$root/tools/check-video-profiles.py"
# The community's invite in About and on the first start's card: its QR code read as a phone would.
python3 -B "$root/tools/check-community.py"
python3 -B "$root/tools/check-backup.py"
# The launcher's pad navigation (one step per push, a steady repeat) and its sound mixer (ticks that
# restart with a fade, no clicks when a voice makes room), each built and run on their own.
python3 -B "$root/tools/check-radio-input.py"
python3 -B "$root/tools/check-mixer.py"
# The package's program image: its size measured, and its budget and malformed files refused.
python3 -B "$root/tools/check-image-size.py"
# A core built with common symbols is refused before and after it is combined and isolated.
python3 -B "$root/tools/check-retro-common-symbols.py"
python3 -B "$root/tools/check-rom-zip.py"
python3 -B "$root/tools/check-rom-7z.py"
"$scratch/build/bin/eden-profiles-check"
"$scratch/build/bin/eden-save-sync-check"
"$scratch/build/bin/eden-mods-check"
"$scratch/build/bin/eden-shader-cache-check"
"$scratch/build/bin/eden-settings-check"
python3 -B "$root/tools/check-remote.py"
# The same against real RomM servers in Docker (only with ROMM_CHECK=1, and Docker).
python3 -B "$root/tools/check-romm.py"
bash tools/check-headless-devices.sh
cp "$scratch/build/bin/eden-headless" build/headless-host/eden-headless
cp "$scratch/build/compile_commands.json" build/headless-host/compile_commands.json
