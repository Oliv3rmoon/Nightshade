#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
[[ $# == 0 || ( $# == 1 && ( "$1" == --devices || "$1" == --graphics || "$1" == --gpu-probe ) ) ]]
devices=OFF
graphics=OFF
probe=OFF
if [[ ${1:-} == --devices ]]; then devices=ON; fi
if [[ ${1:-} == --graphics ]]; then graphics=ON; fi
if [[ ${1:-} == --gpu-probe ]]; then graphics=ON; probe=ON; fi
jobs=${EDEN_BUILD_JOBS:-$(nproc)}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo "Invalid EDEN_BUILD_JOBS: $jobs" >&2; exit 1; }
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
command -v ninja >/dev/null
cache=$(command -v ccache)
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"
bash tools/build-core-fixture.sh
scratch=$(cat .local/headless-cache)
[[ "$scratch" == "${XDG_CACHE_HOME:-$HOME/.cache}"/ps5-eden-headless.* && "$(cat "$scratch/owner")" == "$root" ]]
# Cache the read-only native dependency trees beside the upstream sources.
# Repeated header checks across /mnt/c took minutes before compilation began.
if [[ ! -f "$scratch/sdk/.complete" ]]; then
    mkdir -p "$scratch/sdk"
    cp -a "$root/../ps5-native-app-boilerplate/.deps/native/ps5-payload-sdk/target" "$scratch/sdk/"
    touch "$scratch/sdk/.complete"
fi
if [[ ! -f "$scratch/cdeps/.complete" ]]; then
    mkdir -p "$scratch/cdeps"
    cp -a "${EDEN_CDEPS_SOURCE:-$root/.deps/pacbrew-0.40.2/opt/ps5-payload-sdk/target/user/homebrew}/." "$scratch/cdeps/"
    touch "$scratch/cdeps/.complete"
fi
export PS5_PAYLOAD_SDK="$scratch/sdk"
export EDEN_NATIVE_C_DEPS="$scratch/cdeps"
export PKG_CONFIG_LIBDIR="$scratch/empty-pkgconfig"
export PKG_CONFIG_PATH=
mkdir -p "$PKG_CONFIG_LIBDIR"
cdeps="$EDEN_NATIVE_C_DEPS"
test -f "$cdeps/lib/libcrypto.a"
ffmpeg="$scratch/ffmpeg-native/install"
test -f "$ffmpeg/lib/libavcodec.a" || { echo 'Run tools/build-headless-ffmpeg.sh first.' >&2; exit 1; }
# Where the update check asks (headless/CMakeLists.txt): EDEN_UPDATE_REPOSITORY when it is set
# (empty: the homebrew.page catalog), CMakeLists.txt's default otherwise, never a value an earlier
# configure left in the cache.
update_repository=(-U EDEN_UPDATE_REPOSITORY)
[[ -n ${EDEN_UPDATE_REPOSITORY+set} ]] && update_repository=("-DEDEN_UPDATE_REPOSITORY=$EDEN_UPDATE_REPOSITORY")
cmake -S "$scratch/source" -B "$scratch/native-local" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$root/headless/ps5.cmake" -DPS5_NATIVE=ON -DEDEN_DEVICE_FRONTEND="$devices" \
    -DCMAKE_BUILD_TYPE=Release -DENABLE_LTO=OFF \
    -DEDEN_MOUNTED_STORAGE_ONLY="${EDEN_MOUNTED_STORAGE_ONLY:-OFF}" \
    -DEDEN_PS5_VULKAN="${EDEN_PS5_VULKAN:-OFF}" \
    -DNIGHTSHADE_ENABLE_MGBA="${NIGHTSHADE_ENABLE_MGBA:-OFF}" \
    -DNIGHTSHADE_MGBA_BUILD="${NIGHTSHADE_MGBA_BUILD:-$root/build/retro/mgba/ps5}" \
    -DNIGHTSHADE_ENABLE_FCEUMM="${NIGHTSHADE_ENABLE_FCEUMM:-OFF}" \
    -DNIGHTSHADE_FCEUMM_BUILD="${NIGHTSHADE_FCEUMM_BUILD:-$root/build/retro/fceumm/ps5}" \
    -DNIGHTSHADE_ENABLE_MESEN="${NIGHTSHADE_ENABLE_MESEN:-OFF}" \
    -DNIGHTSHADE_MESEN_BUILD="${NIGHTSHADE_MESEN_BUILD:-$root/build/retro/mesen/ps5}" \
    -DNIGHTSHADE_ENABLE_MESENS="${NIGHTSHADE_ENABLE_MESENS:-OFF}" \
    -DNIGHTSHADE_MESENS_BUILD="${NIGHTSHADE_MESENS_BUILD:-$root/build/retro/mesens/ps5}" \
    -DNIGHTSHADE_ENABLE_BSNES="${NIGHTSHADE_ENABLE_BSNES:-OFF}" \
    -DNIGHTSHADE_BSNES_BUILD="${NIGHTSHADE_BSNES_BUILD:-$root/build/retro/bsnes/ps5}" \
    -DNIGHTSHADE_ENABLE_MELONDSDS="${NIGHTSHADE_ENABLE_MELONDSDS:-OFF}" \
    -DNIGHTSHADE_MELONDSDS_BUILD="${NIGHTSHADE_MELONDSDS_BUILD:-$root/build/retro/melondsds/ps5}" \
    -DNIGHTSHADE_ENABLE_MUPEN64PLUS_NEXT="${NIGHTSHADE_ENABLE_MUPEN64PLUS_NEXT:-OFF}" \
    -DNIGHTSHADE_MUPEN64PLUS_NEXT_BUILD="${NIGHTSHADE_MUPEN64PLUS_NEXT_BUILD:-$root/build/retro/mupen64plus_next/ps5}" \
    -DNIGHTSHADE_ENABLE_MEDNAFEN_VB="${NIGHTSHADE_ENABLE_MEDNAFEN_VB:-OFF}" \
    -DNIGHTSHADE_MEDNAFEN_VB_BUILD="${NIGHTSHADE_MEDNAFEN_VB_BUILD:-$root/build/retro/mednafen_vb/ps5}" \
    -DNIGHTSHADE_ENABLE_POKEMINI="${NIGHTSHADE_ENABLE_POKEMINI:-OFF}" \
    -DNIGHTSHADE_POKEMINI_BUILD="${NIGHTSHADE_POKEMINI_BUILD:-$root/build/retro/pokemini/ps5}" \
    -DNIGHTSHADE_ENABLE_SWANSTATION="${NIGHTSHADE_ENABLE_SWANSTATION:-OFF}" \
    -DNIGHTSHADE_SWANSTATION_BUILD="${NIGHTSHADE_SWANSTATION_BUILD:-$root/build/retro/swanstation/ps5}" \
    -DNIGHTSHADE_ENABLE_GEARSYSTEM="${NIGHTSHADE_ENABLE_GEARSYSTEM:-OFF}" \
    -DNIGHTSHADE_GEARSYSTEM_BUILD="${NIGHTSHADE_GEARSYSTEM_BUILD:-$root/build/retro/gearsystem/ps5}" \
    -DNIGHTSHADE_ENABLE_MEDNAFEN_PCE="${NIGHTSHADE_ENABLE_MEDNAFEN_PCE:-OFF}" \
    -DNIGHTSHADE_MEDNAFEN_PCE_BUILD="${NIGHTSHADE_MEDNAFEN_PCE_BUILD:-$root/build/retro/mednafen_pce/ps5}" \
    -DNIGHTSHADE_ENABLE_GW="${NIGHTSHADE_ENABLE_GW:-OFF}" \
    -DNIGHTSHADE_GW_BUILD="${NIGHTSHADE_GW_BUILD:-$root/build/retro/gw/ps5}" \
    -DNIGHTSHADE_ENABLE_BLASTEM="${NIGHTSHADE_ENABLE_BLASTEM:-OFF}" \
    -DNIGHTSHADE_BLASTEM_BUILD="${NIGHTSHADE_BLASTEM_BUILD:-$root/build/retro/blastem/ps5}" \
    -DNIGHTSHADE_ENABLE_GEOLITH="${NIGHTSHADE_ENABLE_GEOLITH:-OFF}" \
    -DNIGHTSHADE_GEOLITH_BUILD="${NIGHTSHADE_GEOLITH_BUILD:-$root/build/retro/geolith/ps5}" \
    -DNIGHTSHADE_ENABLE_MEDNAFEN_SATURN="${NIGHTSHADE_ENABLE_MEDNAFEN_SATURN:-OFF}" \
    -DNIGHTSHADE_MEDNAFEN_SATURN_BUILD="${NIGHTSHADE_MEDNAFEN_SATURN_BUILD:-$root/build/retro/mednafen_saturn/ps5}" \
    -DNIGHTSHADE_ENABLE_FLYCAST="${NIGHTSHADE_ENABLE_FLYCAST:-OFF}" \
    -DNIGHTSHADE_FLYCAST_BUILD="${NIGHTSHADE_FLYCAST_BUILD:-$root/build/retro/flycast/ps5}" \
    -DNIGHTSHADE_ENABLE_PPSSPP="${NIGHTSHADE_ENABLE_PPSSPP:-OFF}" \
    -DNIGHTSHADE_PPSSPP_BUILD="${NIGHTSHADE_PPSSPP_BUILD:-$root/build/retro/ppsspp/ps5}" \
    -DNIGHTSHADE_ENABLE_AZAHAR="${NIGHTSHADE_ENABLE_AZAHAR:-OFF}" \
    -DNIGHTSHADE_AZAHAR_BUILD="${NIGHTSHADE_AZAHAR_BUILD:-$root/build/retro/azahar/ps5}" \
    -DNIGHTSHADE_ENABLE_VITA3K="${NIGHTSHADE_ENABLE_VITA3K:-OFF}" \
    -DNIGHTSHADE_ENABLE_SWITCH_PAUSE_MENU="${NIGHTSHADE_ENABLE_SWITCH_PAUSE_MENU:-OFF}" \
    -DNIGHTSHADE_VITA3K_BUILD="${NIGHTSHADE_VITA3K_BUILD:-$root/build/retro/vita3k/ps5}" \
    -DNIGHTSHADE_ENABLE_ACHIEVEMENTS="${NIGHTSHADE_ENABLE_ACHIEVEMENTS:-OFF}" \
    -DNIGHTSHADE_RCHEEVOS_CHECKOUT="${NIGHTSHADE_RCHEEVOS_CHECKOUT:-$root/.deps/rcheevos}" \
    -DEDEN_VULKAN_DRIVER="${EDEN_VULKAN_DRIVER:-CUSTOM}" \
    -DEDEN_DEV_VULKAN="${EDEN_DEV_VULKAN:-OFF}" \
    -DCMAKE_C_COMPILER_LAUNCHER="$cache" -DCMAKE_CXX_COMPILER_LAUNCHER="$cache" \
    -DEDEN_DEV_ROM_ID="${EDEN_DEV_ROM_ID:-}" \
    -DEDEN_DEV_PROFILE="${EDEN_DEV_PROFILE:-OFF}" \
    -DEDEN_DEV_PROFILE_TITLE="${EDEN_DEV_PROFILE_TITLE:-$(cat "$root/.local/dev-profile-title" 2>/dev/null || true)}" \
    -DEDEN_DEV_WAIT_CALLERS="${EDEN_DEV_WAIT_CALLERS:-OFF}" \
    "${update_repository[@]}" \
    -DEDEN_UPDATE_GITHUB_PUBLIC_KEY="${EDEN_UPDATE_GITHUB_PUBLIC_KEY:-}" \
    -DCMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH=ON \
    -DCMAKE_PROJECT_yuzu_INCLUDE="$root/headless/inject.cmake" \
    -DEDEN_GPU_PROBE="$probe" -DENABLE_QT=OFF -DYUZU_CMD=OFF -DYUZU_ROOM=OFF -DYUZU_ROOM_STANDALONE=OFF \
    -DYUZU_TESTS=OFF -DBUILD_TESTING=OFF -DENABLE_OPENGL="$graphics" -DEDEN_PS5_OPENGL="$graphics" -DENABLE_CUBEB=OFF \
    -DENABLE_WEB_SERVICE=OFF -DENABLE_LIBUSB=OFF -DYUZU_CRASH_DUMPS=OFF \
    -U 'FFmpeg_*' -DYUZU_USE_EXTERNAL_FFMPEG=OFF -DFFMPEG_DIR="$ffmpeg" \
    -DOPENSSL_INCLUDE_DIR="$cdeps/include" -DOPENSSL_SSL_LIBRARY="$cdeps/lib/libssl.a" \
    -DOPENSSL_CRYPTO_LIBRARY="$cdeps/lib/libcrypto.a" -DOpenSSL_FORCE_SYSTEM=ON \
    -DZLIB_INCLUDE_DIR="$cdeps/include" -DZLIB_LIBRARY="$cdeps/lib/libz.a" \
    -DENABLE_WERROR=OFF -Dzstd_FORCE_BUNDLED=ON -DBoost_FORCE_BUNDLED=ON -Dfmt_FORCE_BUNDLED=ON \
    -DDYNARMIC_ENABLE_NO_EXECUTE_SUPPORT=ON -DDYNARMIC_IGNORE_ASSERTS=OFF \
    -DSDL_UNIX_CONSOLE_BUILD=ON -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_RENDER=OFF -DSDL_GPU=OFF
python3 -B "$root/headless/check_slab_lifetime.py" \
    "$scratch/native-local/headless/include/core/hle/kernel/slab_helpers.h" \
    "$scratch/source/src/core/hle/kernel/slab_helpers.h"
echo "Building Eden with $jobs parallel jobs"
cmake --build "$scratch/native-local" --target eden-headless core -j "$jobs"
python3 -B "$root/tools/check-native-weak-imports.py" "$scratch/native-local/bin/eden-headless"
python3 -B "$root/tools/check-timing-stop.py" "$scratch/native-local"
python3 -B "$root/tools/check-post-processing-paths.py" "$scratch/native-local"
# In every build: an object that saw Eden's own table header would write a table the rest keeps sparse.
python3 -B "$root/tools/check-sparse-header.py" "$scratch/native-local"
python3 -B "$root/tools/check-multiplayer-headers.py" "$scratch/native-local"
# Source checks of the release configuration (development builds opt out: EDEN_SKIP_SOURCE_CHECKS=1).
[[ ${EDEN_SKIP_SOURCE_CHECKS:-0} == 1 ]] && exit 0
python3 -B "$root/headless/check_audio_shutdown.py" "$scratch/native-local/headless/core.cpp" "$scratch/source/src/core/core.cpp"
python3 -B "$root/tools/check-shader-discovery-scan.py" "$scratch/native-local/headless/shader_environment.cpp"
python3 -B "$root/tools/check-audio-queue.py" "$scratch/native-local/headless/sink_stream.cpp" "$scratch/source/src"
python3 -B "$root/tools/check-load-failure.py"
python3 -B "$root/tools/check-guest-fault.py"
python3 -B "$root/tools/check-buffer-and-draw-safety.py" "$scratch/source"
python3 -B "$root/tools/check-nvmap-sparse-pins.py" "$scratch/source"
python3 -B "$root/tools/check-shader-and-cache-safety.py" "$scratch/source"
python3 -B "$root/tools/check-recent-games.py"
python3 -B "$root/tools/check-gpu-stall-timeout.py"
python3 -B "$root/tools/check-update-versions.py" "$scratch/native-local/headless/ncz-registered_cache.cpp"
python3 -B "$root/tools/check-game-folder-mods.py"
python3 -B "$root/tools/check-forwarded-rom.py"
python3 -B "$root/tools/check-game-files-count.py"
python3 -B "$root/tools/check-loader-message.py"
python3 -B "$root/tools/check-system-font-mod.py"
python3 -B "$root/tools/check-library-file.py" "$scratch"
python3 -B "$root/tools/check-start-wait.py"
python3 -B "$root/tools/check-loose-addons.py"
python3 -B "$root/tools/check-update-helper.py"
python3 -B "$root/tools/check-apps.py"
python3 -B "$root/tools/check-wallpapers.py"
python3 -B "$root/tools/check-backup.py"
python3 -B "$root/tools/check-unmapped-log.py"
python3 -B "$root/tools/launcher/strings.py" check
python3 -B "$root/tools/check-nso-memory.py"
python3 -B "$root/tools/check-performance.py"
python3 -B "$root/tools/check-performance-settings.py"
python3 -B "$root/tools/check-gpu-debug.py"
python3 -B "$root/tools/check-startup-performance.py"
python3 -B "$root/tools/check-worker-affinity.py"
python3 -B "$root/tools/check-tsc-fallback.py"
python3 -B "$root/tools/check-jit-protection.py"
python3 -B "$root/tools/check-jit-allocator.py"
python3 -B "$root/tools/check-jit-patch-lookup.py"
python3 -B "$root/tools/check-jit-assert.py"
python3 -B "$root/tools/check-crash-report.py"
python3 -B "$root/tools/check-update-check.py"
python3 -B "$root/tools/check-system-keyboard.py"
python3 -B "$root/tools/check-stream-file.py"
python3 -B "$root/tools/check-streamed-game.py"
python3 -B "$root/tools/check-launcher-theme.py"
if [[ "$probe" == OFF ]]; then
    python3 -B "$root/tools/check-exclusive-monitor.py"
else
    # The graphics-only entry returns before Core construction; its JIT is dead-stripped.
    python3 -B "$root/tools/check-gpu-probe.py" --self-test
    python3 -B "$root/tools/check-native-queue-probe.py"
fi
if [[ "$graphics" == ON ]]; then
    python3 -B "$root/tools/check-native-gpu-thread.py"
    python3 -B "$root/tools/check-gpu-producer-stop.py"
    python3 -B "$root/tools/check-gpu-sync-stop.py"
    python3 -B "$root/tools/check-nvdrv-process-lifetime.py"
    python3 -B "$root/tools/check-integer-buffer-clear.py"
    python3 -B "$root/tools/check-game-capture-shutdown.py"
    if [[ ${EDEN_PS5_VULKAN:-OFF} == ON ]]; then
        python3 -B "$root/tools/check-astc-policy.py" "$scratch/source"
        python3 -B "$root/tools/check-async-lifetimes.py" "$scratch/source"
        python3 -B "$root/tools/check-staging-buffers.py" "$scratch/source/src" \
            "$scratch/native-local/headless/vulkan_staging_buffer_pool.cpp"
        python3 -B "$root/tools/check-texture-evictions.py" "$scratch/source/src" \
            "$scratch/native-local/headless/vulkan-cache/video_core/texture_cache/texture_cache.h"
        python3 -B "$root/tools/check-gc-downloads.py" "$scratch/source"
        python3 -B "$root/tools/check-gpu-kind-map.py" "$scratch/source"
        EDEN_SHADER_BUILD="$scratch/native-local" python3 -B "$root/tools/check-storage-image-spirv.py"
        python3 -B "$root/tools/check-vulkan-cache-save.py" "$scratch/native-local/headless"
        python3 -B "$root/tools/check-shader-start.py" "$scratch/native-local/headless"
    fi
fi

python3 -B tools/check-hud.py
python3 -B tools/check-game-frame-summary.py
