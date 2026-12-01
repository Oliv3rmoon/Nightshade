# Nintendo 64 integration

The Nintendo 64 interpreter is experimental and off by default in native
builds. The core is pinned to
`libretro/mupen64plus-libretro-nx` commit
`15bada85906593376e8fd697f1b0b3af3a20f512`, with the patches and source hashes in
`tools/retro-cores.json`. Its existing copyright notices and licenses remain in
the archived source.

## Experimental native interpreter

The opt-in `NIGHTSHADE_ENABLE_MUPEN64PLUS_NEXT` uses the OpenGL frontend and
the interpreter-only object from `tools/build-retro-core.py --platform ps5`.
`NIGHTSHADE_MUPEN64PLUS_NEXT_BUILD` can select an alternate directory with
that object's matching receipt and source archive. The build checks the object
and source hashes, the patch series, and the recorded interpreter setting. The
native core's identity is `15bada85906593376e8fd697f1b0b3af3a20f512+a5cad31c360f8fd9`.

The launcher marks Nintendo 64 as experimental. The native session starts with
the cached interpreter and can honor a saved pure interpreter choice. Before it
opens a cartridge it checks the core's available CPU options. A stale option
outside that list falls back to the configured interpreter default. Games retain
the typed library path, and saves and settings use the selected player profile.

The 30 November 2026 build produced an x86-64 core object and resolved the
native session adapter's libretro symbols against it. The native receipt checks
accepted the exact object and rejected altered hashes and interpreter settings.
The Linux cached interpreter ran the synthetic cartridge with video, audio,
controller input, state and battery reload, and repeated session teardown.

## Implemented

The libretro session negotiates hardware rendering explicitly. Hosts which only
accept software frames continue to reject hardware cores. A supported GL core
receives a bounded color framebuffer, optional depth/stencil attachment, function
lookup and the reset/destroy callbacks. Duplicate frames retain the last image;
invalid dimensions and frame types stop the session. A live framebuffer cannot
silently grow beyond its allocated maximum.

The EGL bridge creates a separate context which shares textures with Nightshade.
GPU fences order the core's writes and the frontend's reads. The core's program,
vertex arrays, scissor, viewport and other GL state cannot replace the UI's state.
The production presentation loop samples the shared texture, crops it to the
reported frame size and honors libretro's vertical origin. Save-state operations
also run with the core context current. Closing destroys core resources before
releasing the framebuffer/context.

Mupen64Plus-Next publishes its option definitions in `retro_set_environment`.
Pre-launch settings read them without calling `retro_init`, which otherwise
creates directories and a coroutine. Settings therefore remain available with
missing game/BIOS paths and do not start a session or write game saves.

Two upstream issues found by these checks are patched in disposable build copies:

- Desktop Mesa advertises the ARM depth-fetch extension. The shadow shader now
  enables that extension before using its GLSL built-in, fixing the observed
  shader compile/link failure.
- Teardown no longer starts an unstarted emulation coroutine after failed GPU
  setup or an immediate close. It releases the coroutine, clears stale load
  state and frees GLSM's framebuffer metadata, including the frontend-owned
  framebuffer's metadata. The frontend retains ownership of its GL object.

## Reproduce the checks

On Linux with C++20, nlohmann JSON, EGL/OpenGL development libraries, Mesa,
Python 3 and the usual upstream Make build dependencies:

```sh
python3 tools/build-retro-core.py mupen64plus_next --platform host --jobs 4
SYSTEMS_SANITIZE=1 python3 tools/check-retro-hardware.py
SYSTEMS_SANITIZE=1 python3 tools/check-n64-host.py \
  build/retro/mupen64plus_next/host/build/mupen64plus_next_libretro.so \
  --cpu cached_interpreter --output build/n64-cached-host-evidence
```

The runner verifies the shared library's SHA-256 against its build receipt and
uses that patched build identity in state files. Its cartridge is original MIPS
code and an original tiny loader: no commercial ROM, Nintendo IPL, firmware or
SDK objects. Assertions verify CPU markers, three actual framebuffer color
bands, nonzero audio, controller input, exact state restoration, battery reload,
failed GPU creation, close before any frame, repeated launch and preserved
frontend GL state. The cached interpreter is the CPU mode used by the native
opt-in. These are diagnostic checks for the synthetic cartridge. Commercial game
compatibility and performance need separate verification.

`SYSTEMS_SANITIZE=1` instruments the host session and fixture with ASan/UBSan;
the pinned upstream shared core remains its ordinary release build. LeakSanitizer
checks the whole process, including core allocation cleanup, before and after
unloading the shared library.

After building the launcher preview, exercise the production frontend with Mesa
and simulated PS5 input/audio devices:

```sh
python3 tools/check-native-retro-host.py \
  build/retro/mupen64plus_next/host/build/mupen64plus_next_libretro.so \
  --core-id mupen64plus_next --ui-build build/launcher-preview \
  --output build/n64-native-host-evidence
```

That walkthrough covers pre-launch settings, gameplay, pause, save/load, repeat
sessions, failed-save retry and return to the library. The existing DS walkthrough
is the software-frame regression. The hardware contract fixture separately checks
unsupported hosts, failed allocation/context switches, invalid/duplicate frames,
fixed geometry, callbacks and cleanup under ASan/UBSan.

## Initial PS5 cross-compile

The native toolchain now builds the static core and isolates its libretro exports
into `mupen64plus_next-native.o`. ELF inspection confirms x86-64 output, and the
upstream coroutine switch is assembled in `.text`. This is a compile checkpoint,
not an application link, native JIT test or console execution result.

```sh
PS5_PAYLOAD_SDK=/path/to/native/sdk \
EDEN_NATIVE_C_DEPS=/path/to/native/cdeps \
python3 tools/build-retro-core.py mupen64plus_next --platform ps5 \
  --toolchain tools/retro-n64-ps5.cmake --jobs 3
python3 tools/check-retro-toolchain.py
```

The N64 toolchain takes OpenGL headers from the native dependency bundle. A pinned
patch selects standard allocation declarations instead of BSD's rejected
`malloc.h` in three GLideN64 files. Make compiler extraction uses a fresh CMake
cache on every build, so changing a toolchain or one of its included files cannot
silently retain old compiler flags. The regression check passed on macOS and
Linux. Make objects already build in fresh disposable source copies.

The 11 November patch identity was
`15bada85906593376e8fd697f1b0b3af3a20f512+da4840da627bfae8`.
It changed on 2026-11-11, when `mupen64plus-next-no-common.patch` joined the
series: the PS5 build now compiles the core with `-fno-common`, because the
previous PS5 object (`+1612cf465c5e7a20`) held 1,065 common symbols, the
machine state `g_dev` among them, that isolation turned into locals with no
storage. `tools/build-retro-core.py` now refuses a core with any common symbol
before it is combined, after `ld -r` and after isolation
(`tools/check-retro-common-symbols.py`). Host builds keep upstream's flags, but
their identity changes with the patch series too.
The native interpreter opt-in uses the newer patch identity above. No PS5 N64
object has run on a console at this checkpoint.

## Remaining before console availability

- Qualify the native interpreter on PS5, including EGL context sharing, GPU
  synchronization and repeated launch and teardown. Include the exact
  corresponding source and receipts with any build distributed for testing.
- Integrate per-system controller mapping, additional players and feedback.
  The host diagnostic currently checks one emulated controller.
- Audit/isolate upstream Transfer Pak, 64DD, shader-cache and configuration file
  paths. The generic battery save is isolated by Nightshade; that does not prove
  every upstream sidecar path is isolated. iQue is not covered by this core pin.
- Constrain settings to the supported renderer/threading modes and validate
  resolution changes. This checkpoint uses GLideN64 with its ordinary renderer;
  parallel RDP/RSP, Angrylion and threaded graphics are not qualified.
- Add N64-specific activity artwork and complete real-game/PS5 testing. The four
  existing emblems are not mislabeled as Mupen64Plus-Next.

Do not infer full N64 support or the 21-system goal's completion from these host
tests. No N64 package has been published or installed by this checkpoint.
