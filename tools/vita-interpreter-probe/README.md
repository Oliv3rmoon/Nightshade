<!-- SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Vita CPU interpreter host probe

Run the optimized probe with the checked-in dependency lockfile.

```sh
cargo test --locked --release --manifest-path tools/vita-interpreter-probe/Cargo.toml
```

The probe uses the pinned, MPL-2.0 `touchhle-arm-interpreter` crate through its
Rust API. It exercises ARM and Thumb interworking, SVC return and resume, guest
reads, writes and null faults, positive instruction budgets, single stepping,
VFP and context restoration, and two Thumb-2 NEON instructions emitted by the
VitaSDK build of the original Ripple Lights fixture.

This probe runs on the host with the crate's default guest memory. Integration
with Vita3K needs an entry point that accepts Vita3K's existing guest memory,
Vita thread-local registers and exclusive-monitor semantics. The pinned crate
executes one instruction if it receives a zero budget, so its caller must avoid
passing zero or the interpreter must handle zero explicitly. Native PS5 SDK
linking and Vita title execution require separate verification.

## Run the original Ripple Lights program

Build the default VitaSDK diagnostic and collect the plain ELF's symbols. The
verified run used the November 23, 2026 VitaSDK archive with GNU ARM 15.2.0.

```sh
cmake -S tools/vita-diagnostic -B build/vita-diagnostic \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" -DCMAKE_BUILD_TYPE=Release
cmake --build build/vita-diagnostic
"$VITASDK/bin/arm-vita-eabi-nm" -n build/vita-diagnostic/ripple_lights \
  > build/vita-diagnostic/ripple_lights.symbols
mkdir -p build/vita-diagnostic/readback
python3 -B tools/vita-interpreter-probe/check-neon-patch.py \
  --elf build/vita-diagnostic/ripple_lights \
  --symbols build/vita-diagnostic/ripple_lights.symbols \
  --readback build/vita-diagnostic/readback
```

The checker applies the MPL-2.0 decoder patch to an archive of the pinned
interpreter. It runs the instruction checks and then loads the original ELF at
its VitaSDK entry. The standalone runner implements the SDK calls that Ripple
Lights uses for memory, startup, display, controller input, and exit. It verifies
every pixel across three 960×544 framebuffers, writes their RGB readbacks,
checks 240 guest vblanks, and requires a clean exit. It ran the optimized ELF
in 8,028,992 guest instructions.

Omit the ELF arguments to run the instruction checks alone. Use
`--source /path/to/interpreter` to reuse a Git checkout at the pinned
revision. The checker leaves that checkout intact.

## Check the PS5 SDK link

The SDK probe builds the same pinned interpreter and NEON patch without the Rust
standard library. The C bridge copies each instruction or data access through a
caller-provided function. The caller owns guest memory permissions and lifetime.
The link check audits the bound imports and the ELF stack permissions.

Install Rust's `x86_64-unknown-freebsd` target libraries for your Rust
toolchain. Provide the pinned interpreter checkout, the SDK's `target` sysroot,
and Clang, LLD, and LLVM inspection tools.

```sh
python3 -B tools/vita-interpreter-probe/sdk/check-sdk.py \
  /path/to/interpreter /path/to/ps5-sdk/target
```

The optional `--vita3k /path/to/vita3k-libretro` check builds and runs the host
C++ bridge suite with Vita3K's pinned CPUContext. Set `--fmt-include` to the
header directory if fmt is outside the compiler's include paths. On Linux
x86_64, `--run-host` also runs the C driver with the exact cross-built archive.

The optional Vita3K adapter uses version 2 of the C bridge. It preserves the
thread-local CP15 registers and stops at Vita3K's generated Thumb guest-return
instruction. It checks and copies each access against the live flat memory
allocator and permissions while holding Vita3K's memory locks. Page-table
renderer mappings and shared guest exclusive instructions need separate
integration. Native PS5 playback still needs a console test.

The CPU factory, interpreter adapter, original allocator, and backing memory
sources also compiled as PS5 x86-64 objects. Use C++23 and enable RTTI for
Vita3K logging. The Vita3K source patch selects the PS5 SDK's declared x86
signal-context field in the backing memory code.

## Build the opt-in Vita3K host core

Use a disposable Vita3K-libretro checkout at
[`5ca83a84d636d7f35ea5091763d18e11af914d4d`](https://github.com/WizzardSK/vita3k-libretro/tree/5ca83a84d636d7f35ea5091763d18e11af914d4d)
with its pinned recursive submodules and Linux x86_64 build dependencies.
The CMake option selects the bridge when building the core. The normal Vita3K
configuration continues to select its existing Dynarmic backend.

From the Nightshade repository, set `VITA3K_SRC` to that checkout and
`INTERPRETER_SRC` to the pinned interpreter checkout. Build the bridge with the
Rust x86_64 Linux target, LLD, and LLVM archiver installed.

```sh
probe="$PWD/tools/vita-interpreter-probe"
work="$(mktemp -d)"
python3 -B "$probe/sdk/build_cpu.py" "$INTERPRETER_SRC" "$work/bridge" \
  --target x86_64-unknown-linux-gnu
git -C "$VITA3K_SRC" apply --unidiff-zero "$probe/vita3k/vita3k-runtime.patch"
cmake -S "$VITA3K_SRC" -B "$work/core" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DCMAKE_CXX_SCAN_FOR_MODULES=OFF \
  -DBUILD_LIBRETRO=ON -DVITA3K_ENABLE_NIGHTSHADE_INTERPRETER=ON \
  -DVITA3K_NIGHTSHADE_BRIDGE_ARCHIVE="$work/bridge/libnightshade_vita_sdk_probe.a" \
  -DVITA3K_NIGHTSHADE_BRIDGE_INCLUDE_DIR="$work/bridge"
cmake --build "$work/core" --target vita3k_libretro
cmake --build "$work/core" --target interpreter-cpu-tests interpreter-memory-tests
ctest --test-dir "$work/core" --output-on-failure -R '^interpreter-(cpu|memory)$'
```

The Nightshade Session checker pins the local library by its digest and requires
a message confirming the bridge executed guest code. It supplies the flat-memory
option and checks video and controller input with the original VPK.

```sh
core="$work/core/lib/vita3k_libretro.so"
EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 python3 -B \
  tools/check-retro-session.py "$core" --core-id vita3k \
  --vita-vpk build/vita-diagnostic/ripple-lights.vpk \
  --vita-audio-vpk build/vita-diagnostic/pulse-beacon.vpk \
  --vita-interpreter-sha256 "$(sha256sum "$core" | cut -d ' ' -f1)"
```

The Linux x86-64 replay used an isolated Ubuntu environment with Clang 20 and
Mesa in surfaceless mode. The tested libretro library used the freestanding
bridge and contained no Dynarmic backend symbols. The original VPK booted,
responded to Cross, closed, and reopened with the frontend graphics state
restored.

The second original fixture, Pulse Beacon, sends 128-frame stereo buffers from
Vita's audio API. It fills the queue faster than the frontend reads it. The
checker requires at least 4,096 consecutive bit-exact 48 kHz sample pairs while
checking the display and Cross input. The bridge now waits for both time budget
and ring capacity before accepting another buffer. A stop wakes the waiting
producer and ends its enqueue.

## Check the statically linked core on Linux

To test how the core links alongside other emulators, make one relocatable
object from the Vita3K Ninja build. The packager retains the reachable core
and renames the 25 public libretro entry points to `vita3k_retro_*`. Only
those renamed entry points stay global.

```sh
python3 -B "$probe/sdk/isolate_core.py" "$work/core" "$work/isolated"
core="$work/isolated/vita3k-native.o"
EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 python3 -B \
  tools/check-retro-session.py "$core" --core-id vita3k --vita-static \
  --vita-vpk build/vita-diagnostic/ripple-lights.vpk \
  --vita-interpreter-sha256 "$(sha256sum "$core" | cut -d ' ' -f1)"
```

Use LLVM's linker, symbol inspector, and object copier for this build. The
Linux check used LLVM 20 and a C++ compiler with C++20 support. Set `LDFLAGS`
if the C++ compiler needs a custom linker search path. The checker passed
with the isolated object, the original VPK, and Vita3K's
interpreter active through startup, input, video, and cleanup. This verifies the
static libretro entry points on the Linux test build.

## Build the experimental PS5 adapter

Use Linux x86-64, Clang and LLVM 18, Ninja, Make, and the Rust
`x86_64-unknown-freebsd` target. Set `PS5_PAYLOAD_SDK` to the SDK root,
`PS5_APPLICATION_PIE` to its application linker script, and `NATIVE_C_DEPS`
to Nightshade's PS5-target curl, OpenSSL, zlib, libpsl, and zstd prefix.
Provide the pinned Vita3K and interpreter checkouts as above. The Vita3K
checkout should be disposable and have its pinned recursive submodules.
Use the `FFmpeg-n7.1.2` GitHub source archive as `FFMPEG_ARCHIVE`. The
build checks its digest and builds the codec version used by Vita3K.

```sh
probe="$PWD/tools/vita-interpreter-probe"
work="$(mktemp -d)"
python3 -B "$probe/sdk/build_cpu.py" "$INTERPRETER_SRC" "$work/bridge" \
  --target x86_64-unknown-freebsd
git -C "$VITA3K_SRC" apply --unidiff-zero "$probe/vita3k/vita3k-runtime.patch"
git -C "$VITA3K_SRC/external/cubeb" apply "$probe/vita3k/cubeb-ps5.patch"
bash "$probe/sdk/build-native-ffmpeg.sh" "$FFMPEG_ARCHIVE" "$work/ffmpeg"
bash "$probe/sdk/build-native-core.sh" "$VITA3K_SRC" "$work/core" \
  "$work/bridge" "$work/ffmpeg" "$NATIVE_C_DEPS"

archives=(--archive "$work/bridge/libnightshade_vita_sdk_probe.a")
for lib in avformat avcodec swscale avutil avfilter swresample; do
  archives+=(--archive "$work/ffmpeg/lib/lib$lib.a")
done
for lib in curl ssl crypto z psl zstd; do
  archives+=(--archive "$NATIVE_C_DEPS/lib/lib$lib.a")
done
python3 -B "$probe/sdk/isolate_core.py" "$work/core" "$work/isolated" \
  --target lib/vita3k_libretro.a --linker ld.lld-18 --nm llvm-nm-18 \
  --objcopy llvm-objcopy-18 --ps5-openssl-common "${archives[@]}"
core="$work/isolated/vita3k-native.o"
python3 -B "$probe/sdk/check-vita-pie.py" --core "$core" \
  --sdk "$PS5_PAYLOAD_SDK" --gl .deps/ps5-opengl-sdk-1.0.2/sdk \
  --pie "$PS5_APPLICATION_PIE" --unwind tools/unwind.ld \
  --libretro-header third_party/libretro/libretro.h --out "$work/link-audit"
python3 -B "$probe/sdk/native_receipt.py" record "$work/bundle" \
  --vita-source "$VITA3K_SRC" --interpreter-source "$INTERPRETER_SRC" \
  --build-dir "$work/core" --native-object "$core" --link-audit "$work/link-audit"
NIGHTSHADE_ENABLE_VITA3K=ON NIGHTSHADE_VITA3K_BUILD="$work/bundle" \
  bash tools/build-headless-native.sh --graphics
```

The adapter accepts compatible Vita homebrew VPKs and unpacked application
folders. It stages the selected content in Nightshade's scoped OpenGL session.
The SDK link probe verified all 25 libretro
entry points and resolved all runtime imports. Checking launch, controller
response, video, and return to the library requires a PS5 console.
