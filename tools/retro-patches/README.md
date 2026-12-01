# Pinned core patches

The source archives remain exact upstream archives. `build-retro-core.py` verifies
each patch's SHA-256 from `retro-cores.json` and applies it only inside the disposable
Make build copy or verified CMake source copy. Build receipts record the patch list and derive a distinct core
identity from the source revision, patch hashes and pinned dependency revisions. Native inclusion verifies the
same chain; save states use that build identity.

`fceumm-save-lifetime.patch` (Nightshade, 2026-11-07) clears iNES and UNIF cartridge
descriptors after closing a game. The core's save-memory API otherwise tests stale
cartridge pointers before FDS memory when switching systems in one process. The
real-core NES-to-FDS regression verifies the returned disk buffer, disk controls,
states and profile saves. The original GPL notices remain in the upstream source.

The mGBA patches (Nightshade, 2026-11-11) preserve its original MPL-2.0 notices.
Both change only builds that define `__PROSPERO__`; host builds are unchanged.

- `mgba-ps5-config.patch` gives the PS5 build no `portable.ini` and no
  configuration folder. Upstream reaches `getcwd` and then `getenv("HOME")` from
  `mCoreLoadConfig` while loading every game; the PS5 has no `HOME`, and another
  PS5 port reported its Game Boy Color start ending in `getcwd`. Loading and saving
  `config.ini` now stop on an empty folder instead of using `/config.ini`, and the
  GB/GBA BIOS fallback no longer tries `/gb_bios.bin` or `/gba_bios.bin`. Settings
  still come from the libretro frontend and BIOS files from its system folder.
- `mgba-ps5-memory.patch` sets `DISABLE_ANON_MMAP` for PS5, so mGBA allocates its
  ROM, RAM and save buffers with `calloc` instead of anonymous `mmap`. On PS5 those
  mappings come from the small flexible-memory pool, and a failed `mmap` returns
  `MAP_FAILED`, which no mGBA caller checks. The native app serves `calloc` from
  its title heap. Sanitized host builds already use this allocator path.

`tools/check-retro-mgba-config.py` compiles mGBA's configuration and memory
sources with `-D__PROSPERO__` and aborting `getcwd`, `getenv` and `mmap`. The
unpatched pinned source must abort, and the patched source must pass. It also
checks objects compiled with `-D__PROSPERO__ -c`. The patched `config.c` must not
reference `getcwd`, `__getcwd_chk`, `getenv`, `secure_getenv`, `realpath` or
`__realpath_chk`. The patched `src/gb/core.c` and `src/gba/core.c` must neither
reference `mCoreConfigDirectory` nor contain a `/<model>_bios.bin` path, and the
unpatched objects must show both. This is host evidence for the PS5 code paths,
not console execution.

The bsnes patches (Nightshade, 2026-11-07) preserve its original notices:

- `bsnes-static-coroutines.patch` places the unchanged System V coroutine swap
  instructions in an executable, non-writable text section when
  `LIBCO_STATIC_TEXT` is enabled for the PS5 build. It avoids the upstream Clang
  path's runtime executable-data protection change. The x86-64 host check verifies
  the exact bytes/section flags and exercises 150,000 switches with nested handoffs
  and stack-local preservation; it does not qualify console execution.
- `bsnes-frontend-saves.patch` adds an explicit save flush for the live frontend
  and prevents a failed frontend VFS open from falling back to an ordinary disk
  write. Nightshade collects these files in bounded memory and atomically commits
  the collection to a game-bound, profile-specific save file. A failed commit
  leaves the game paused for retry.
- `bsnes-owned-lifetimes.patch` releases prior nall vector ownership on assignment
  and frees owned SNES coroutine stacks on destruction. Linux LeakSanitizer found
  these leaks during repeated real-core sessions and library unloading. The
  patched session passes that check without suppressions; a separate ownership
  fixture checks copy/move/self assignment and destruction.

The melonDS DS patches (Nightshade, 2026-11-08) preserve the original notices:

- `melondsds-static-library.patch` adds a static library target for the native
  app. The build combines its explicit static dependencies before isolating
  symbols, so the DS frontend, emulator, DSP, networking and compression code
  remain private to this core's object.
- `melondsds-optional-pcap.patch` guards direct-mode-only includes, adapter
  helpers and formatting. Indirect libslirp networking still compiles when
  dynamic PCap loading is unavailable. No networking runtime claim follows
  from this build check.
- `melondsds-ps5-threads.patch` selects the SDK's POSIX clock declarations for
  libretro-common's thread translation unit and omits its optional thread-name
  call on PS5, matching the existing native audio implementation. Mutexes,
  conditions, thread creation and joins keep their upstream implementation.
- `melonds-jit-aliases.patch` targets the pinned `melonds` dependency. It connects
  the x86 JIT cache to Nightshade's owned RW/NX allocation and separate RX alias.
  The emitter writes and patches through the writable view while keeping branch
  targets and entry points in the executable view. The optional fast-memory path
  is disabled for this integration, including its fault-handler installation and
  large virtual-address reservation; ordinary JIT memory access remains enabled.
  Host validation uses Mach remapping on macOS and anonymous `memfd` backing on
  Linux, with an RX protection transition for translated x86 cache visibility.
  Those host transitions do not run in the PS5 build.
- `melondsds-jit-memory-options.patch` hides the unavailable fast-memory option
  and detects NEON using the actual compiler target. This allows an x86 host build
  on an ARM Mac without accidentally selecting ARM intrinsics.

Dependency snapshots are reconstructed from full Git commit IDs and checked
against exact archives on every build. Moving revisions, changed snapshots and
archives, out-of-tree symlinks and checkouts at a different commit are refused
without resetting the checkout. Uncommitted checkout changes remain untouched
and are excluded from the snapshot. CMake uses those snapshots with FetchContent
fully disconnected.

The Mupen64Plus-Next patches (Nightshade, 2026-11-08) preserve its original notices:

- `mupen64plus-next-desktop-depth-fetch.patch` enables the advertised ARM depth
  fetch extension in the desktop GLSL header before its shadow shader references
  `gl_LastFragDepthARM`. Mesa advertises this extension on desktop GL too; without
  the declaration the shader fails compilation and its program cannot link.
- `mupen64plus-next-session-lifetime.patch` prevents teardown from starting an
  emulation coroutine when no frame has run, including failed graphics-context
  creation. It also frees the owned coroutine, clears stale load state, and frees
  GLSM framebuffer metadata between sessions. A failed context previously let teardown execute graphics operations
  in the frontend context. The real-core regression checks that this context's
  viewport/scissor state survives failure, immediate close and repeated launch.
- `mupen64plus-next-no-common.patch` (2026-11-11) compiles the core with
  `-fno-common` when `NIGHTSHADE_NO_COMMON=1`, which the PS5 build sets. Upstream
  uses `-fcommon`, so its 1,065 tentative globals (including `g_dev`) were
  common symbols. `ld.lld -r` leaves those unallocated, and isolation then made
  them storage-less locals without an error. Each name has exactly one tentative
  definition in the core, so `-fno-common` links unchanged. Host builds keep
  upstream's flag. `build-retro-core.py` combines and isolates every PS5 core
  with `isolate_static_core` in `tools/retro_common_symbols.py`. That function
  refuses any common symbol in the static inputs, the combined object and the
  isolated object, and has no option to skip those refusals.
  `tools/check-retro-common-symbols.py` runs the same function on a fixture and
  verifies the builder's call and the order of the steps.

A patch's optional `dependency` field selects one pinned dependency. The builder
applies it to a separate verified snapshot, retaining the pristine upstream
archive and checkout. The destination is included in the core identity and checked
by native inclusion and package validation. A changed patch, destination, snapshot
or build receipt cannot be silently reused under the prior identity.

Distribute these patches and the build recipes together with the exact upstream
source archive whenever delivering a core built with them.
