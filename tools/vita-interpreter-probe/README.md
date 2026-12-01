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

The host and SDK checks cover the interpreter, the memory callbacks, and an
isolated link. Vita3K still needs to select this backend at runtime and connect
it to synchronized guest memory, thread-local registers, shared exclusive
access, and its guest-return sentinel. Native PS5 playback still needs a
console test.
