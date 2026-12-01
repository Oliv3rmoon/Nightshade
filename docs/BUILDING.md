# Building ProsperoEden

ProsperoEden builds on Linux (Ubuntu 26.04; WSL works). One command builds the release:

```bash
make
```

The first run fetches every dependency at its pinned revision, builds the RADV driver and
Eden for the PS5, and writes the release files to `dist/`:

- `Nightshade-vX.Y.Z.zip`: the `PPSA99008` folder to copy to `/data/homebrew/PPSA99008`;
- `SHA256SUMS` (the ZIP's checksum) and `release-notes.md`.

The app package includes an exact-title one-shot helper built from the pinned upstream
[PS5-Lapy-JB-Daemon](https://github.com/blackbearreloaded/PS5-Lapy-JB-Daemon) source. Its generated
manifest, ELF hash, protocol hash, title and required retry feature are checked before packaging.
At runtime a resident Lapy service gets the first bounded opportunity; otherwise ProsperoEden
sends the packaged helper to the local ELF loader on TCP port 9021. Without that loader or a
resident service, ProsperoEden has no access to its data and says so; it keeps no second copy of it in its sandbox.

The pinned commit includes the donor-release and firmware 13.60 corrections merged in
[PS5-Lapy-JB-Daemon PR #48](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon/pull/48) and
[PR #49](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon/pull/49), plus the guarded
target-lifetime and fail-closed accounting changes from
[PR #50](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon/pull/50).
The previous `54a095c` pin passed five automated launch/elevate/close cycles on both firmware 6.02
and 12.70 with root `/data` access and balanced donors. The pinned `57fcc19` helper completed the
target-exit stress and a full one-shot elevation on firmware 12.70; it still requires an attended
ProsperoEden qualification run on firmware 6.02.

The first build takes a while (RADV and Eden are large). Later builds reuse everything that
already exists: the dependencies, this checkout's build cache in
`~/.cache/ps5-eden-headless.<hash>`, and ccache.

## Make targets

| Target | What it does |
|---|---|
| `make` / `make release` | Release files in `dist/` |
| `make package` | Only the app folder, `build/release/PPSA99008` |
| `make install PS5_HOST=<address>` | Copy `build/release/PPSA99008` to a console over FTP (close ProsperoEden first) |
| `make dev DEV_TITLE=<title ID>` | Development build, `build/dev/PPSA99008` (or `EDEN_DEV_PACKAGE_DIR`): profiling counters, `dev-settings.txt` switches, boots the given title |
| `make test` | Host (Linux) build of the emulator and its test suites |
| `make deps` | Fetch missing dependencies at their pinned revisions |
| `make deps-status` | List the dependencies, where they live and whether they match their pins |
| `make prepare` | Everything besides Eden itself: build cache, FFmpeg, packaging tool, driver stub, RADV |
| `make toolchain` | Check the host tools |
| `make clean` | Remove `build/` and `dist/` |
| `make distclean` | Also remove the fetched `.deps` and this checkout's build cache |

`JOBS=<n>` sets the number of parallel compile jobs (default: all cores).

For Belladonna, the dependency manifest pins the public base, a checked Git
bundle with the corresponding driver source changes, and the exact commit to
build. A fresh dependency fetch combines those inputs and verifies the checked
out revision. The queue submission change uses the existing shader cache ID.

Set `EDEN_MOUNTED_STORAGE_ONLY=ON` for the native app validation build when its
data directory is already exposed to the app. After preparing the native build
dependencies, run `tools/build-headless-native.sh --graphics` with that setting.
The application checks write access to its own data directory and records the
result in the boot trace. The output is a native validation ELF.

For the experimental Switch pause menu, build with
`NIGHTSHADE_ENABLE_SWITCH_PAUSE_MENU=ON tools/build-headless-native.sh --graphics`.
In local solo OpenGL gameplay, Touchpad + L1 opens Resume and Return to Library.
The menu waits for the guest and renderer before taking over the display. The
Vulkan and streamed gameplay paths use their existing input handling.

The native link resolves optional, unimplemented Mesa entrypoints to zero while keeping
required SDK module imports. With LLD 21 or newer, `tools/link-headless-native.sh` selects
`-z nodynamic-undefined-weak`: those versions otherwise retain optional imports when SDK
shared-library stubs are inputs. LLD 18 uses the existing `--no-dynamic-linker` behavior.
`tools/check-native-weak-imports.py` checks the actual linked executable before packaging;
the native converter then validates the remaining required imports against SDK stubs.
The linker option is documented in the [LLD ELF manual](https://github.com/llvm/llvm-project/blob/llvmorg-21.1.8/lld/docs/ld.lld.1).

`EDEN_UPDATE_REPOSITORY=<owner>/<name>` makes the app's update check ([Updating](INSTALL.md#updating))
ask that GitHub repository's releases instead of the homebrew.page catalog;
`EDEN_UPDATE_REPOSITORY=` (empty) asks the catalog. Left unset, the default in
`headless/CMakeLists.txt` applies: `Oliv3rmoon/Nightshade`, this release line's own, so
`make release` and the release workflow build a Nightshade that is offered Nightshade's releases. A build with a repository offers a release
when it is the repository's newest one that is neither a draft nor a pre-release
(`releases/latest`), its tag is `v` and the content version as `tools/ci/make-dist.py` names it
(`v1.005.100` for `01.005.100`) and higher than the running one, and it has `SHA256SUMS` and a ZIP
named `<anything>-<tag>.zip` that `SHA256SUMS` lists (one). The ZIP is checked against that
SHA-256, and the update helper still checks the title ID and version in what it unpacks.
The default GitHub check uses TLS and the release's own `SHA256SUMS`. Build with
`EDEN_UPDATE_GITHUB_PUBLIC_KEY` to require a publisher signature for stable and test builds.
See [signing Nightshade releases](../headless/update_check/README.md#signed-nightshade-releases).
A renamed repository follows GitHub's redirect to
`https://api.github.com/repositories/<number>/releases/latest`. The update check's host test is
`tools/check-update-check.py` (also run by every release build, and as `eden-update-check` by
`make test`).

The download sources and the save sync can be checked against real RomM servers and
ftpsrv, the console's FTP server, in Docker (`ROMM_CHECK=1 tools/check-romm.py`, or `ROMM_CHECK=1 make
test`; it is not part of a plain `make test`, since it pulls several server images and, while it
runs, an FTP server without a sign-in listens on the computer's network): for each version (default: the oldest the save sync takes, `kMinimumVersion` in
`headless/remote/romm/romm_saves.h`, the newest it was checked with, and one older than the oldest,
which has to be refused) it starts a RomM with fake games (`tools/romm-test/`), scans them,
downloads them as a download source (a game of 400 MB stopped part way and gone on with, compared
byte for byte; updates and DLC, a cancel, two sources, the queue kept), plays a second console and
a phone against its save sync, and takes it down again. It needs Docker with Compose (without it,
it is skipped); the first run of a version downloads its image (about 1.2 GB on disk, MariaDB's
0.5 GB once; ftpsrv's is built once). ftpsrv runs on the host's network while the check runs (its
passive mode needs it). `tools/check-remote.py` has what needs no server, and against stand-ins
(`tools/romm-mock-server.py`, `tools/ftp-mock-server.py`) only what a real RomM and ftpsrv do not
show on demand: a server that caps its pages or cannot resume, games told apart by metadata ids
and title IDs, another file name on a second source, and a full drive. Raise
`kMinimumVersion` only to a version this check passes with.

## Dependencies

Every input is pinned in `tools/deps.json` and fetched by `make deps` (`tools/deps.py`) only when
it is missing: archives are checked against their SHA-256/SHA-512 before use and git
repositories are fetched at their pinned commit. Nothing that already exists is modified, so a
checkout you work in stays at whatever revision it has (`make deps-status` shows it).
Downloads are cached in `~/.cache/prosperoeden-deps` (`PROSPEROEDEN_DEPS_CACHE`).

Inside this repository, in `.deps/`:

- **Eden** at commit `67bada77f8a43a90da2e94e89b8e7da73c256989` (GitHub mirror archive), with
  Eden's own hash-pinned packages, which its configure step downloads. The PS5 frontend in
  `headless/` replaces and derives sources at configure time (`headless/inject.cmake`). This
  fork also patches a few of Eden's files when `make prepare` extracts them
  (`tools/eden-patches/*.diff`, applied in name order as one set; a tree with another set gets the files they touch back from the archive first): faster reads of game files,
  per-game cache storage, bounds-checked shader local memory, CPU reads of GPU-cached pages
  without reactive flushing, the shader instructions `ATOM.CAS` and `ATOMS.CAS` (compare and swap in global and
  shared memory), and coherent storage buffers in shaders that use atomics, so a wait on another
  workgroup's write or an emulated atomic's retry reads memory instead of a stale cached copy. The
  cache operation of a global load or store (`LDG`/`STG` `.CG`, `.CV`, `.WT`) is kept, so a read the
  game marks to skip the cache reads memory too, and a game's settings can make more storage buffers
  coherent ([Settings](SETTINGS.md#for-testing-a-game-that-stops-the-gpu)).
- **FFmpeg** at the commit Eden pins, built with only the decoders games use.
- **PS5 OpenGL 4.6 SDK 1.0.2** (release archive), for the launcher and the OpenGL renderer.
- **OpenSSL, zlib, libcurl and libpsl** from pacbrew v0.40.2.
- **LLVM 18.1.8 compiler-rt** emulated-TLS sources and **fmt 12.1.0** headers.
- **PS5-Lapy-JB-Daemon** at its pinned compatibility-fork commit, its pinned **ps5log** build input,
  and the official **PS5 Payload SDK v0.42** used only to build the exact-title one-shot helper.
  Eden itself continues to use the boilerplate's Payload SDK v0.42.

Next to this repository (`../`), as git checkouts:

- **ps5-native-app-boilerplate**: the PS5 Payload SDK v0.42, the runtime `libc.prx` and the
  native packaging tool;
- **[Belladonna](https://github.com/Oliv3rmoon/Belladonna)** (`../belladonna`): Nightshade's
  RADV driver, a fork of Mihawk's PS5_Mesa. Its `nightshade` branch carries Nightshade's changes
  to the driver as commits (the display's lifetime and the 120 Hz output a game session can ask
  for, the shader cache on disk for an elevated app, the GPU stall report, and others; its README
  lists them). The build uses the pinned commit as it is.
- **Mihawk's PS5_Vulkan and PS5_PayloadSDK** (`../mihawk-vulkan-review`, `../mihawk-sdk-review`):
  the recipe that builds RADV, and the SDK it is built with. `make prepare` builds RADV once and
  isolates it beside the OpenGL Mesa (`tools/isolate-radv.py`). The three checkouts have to be at
  the commits `tools/deps.json` pins; when Belladonna's pin changes, `make prepare` builds RADV
  again from the new commit (only what changed compiles).

RADV's shader cache on disk is keyed by the driver's build id, `shader_cache_id` in
`tools/deps.json`. It is the Belladonna commit that last changed how shaders compile, and changes
only when a Belladonna commit does that again: a driver update that compiles shaders as before
keeps every game's cache. It was Mihawk's `1ba9874` up to v1.010.012. Belladonna 1.0 (v1.010.015)
moved it to Belladonna's `9bebc54`, the commit that gives every final graphics pipeline a new
cache key: the driver could not find those pipelines in an older cache whatever the id said, so
each game's shaders are compiled again once, and the new id keeps the older entries out.
Belladonna 1.0.1 changes no shader compilation, so it keeps `9bebc54` and every game's cache.

The `libSceAgcDriver` import facade both drivers link against is built from
`tools/stubs/libSceAgcDriver.c`. Small contracts from our research repositories are in
`third_party/`.

## Launcher

The launcher (`headless/prosperoeden`) draws with OpenGL through the PS5 OpenGL SDK and plays its
sounds through the console's audio output; it needs no other library. Its font atlas, artwork
and sounds are committed in `headless/prosperoeden/ui`, so a build does not regenerate them.
The tools that made them are in `tools/launcher`:

- `assets.sh` bakes the font (`third_party/fonts/Montserrat-Medium.ttf`) and renders the art from
  the source pictures in `sce_sys/`; it needs a host C++ compiler and Python with Pillow.
- `process-sfx.py` trims and levels the raw sound effects (needs `ffmpeg` and `numpy`).
- `bake-loading-text.py` writes the lettering of the loading screen
  (`headless/loading_text.glsl`).
- `loading-preview.sh` draws the loading screen on a PC at a few moments of a game's start, with
  the shader both renderers use (`headless/loading_scene.glsl`) and a cover of your choice.
- `preview.sh` draws every launcher screen on a PC (Mesa's software renderer, sample games) to
  PNG files or a video, with the same code, shaders and font as on the console.
- `strings.py` keeps the translations: `extract` writes the template (`launcher.pot`) from the
  text in the code, `new <tag>` starts a catalog in `headless/prosperoeden/ui/lang`, and `check`
  fails on missing or stale text, changed placeholders and characters the font does not have.
- `text-check.sh` compares the launcher's right-to-left text code with ICU on generated lines
  and on every translation (needs `libicu-dev`).

What the PS5's home screen shows for the app is in `sce_sys/`, as it goes into the package:
`param.json` (title, ID, version, and the 120 Hz output declaration), `icon0.png`, `pic0.dds`,
`pic1.dds` and `snd0.at9`. The pictures' sources are beside them; `tools/render-home-art.py` draws
them all (Nightshade's flower, berries and leaves) and writes the DDS files from them.

### NES HD packs

Build FCEUmm with `python3 tools/build-retro-core.py fceumm`. A native build
uses `--platform ps5 --toolchain tools/retro-ps5.cmake` with the prepared SDK
and `NIGHTSHADE_ENABLE_FCEUMM=ON` when building Nightshade with OpenGL.

For `Pattern.nes` or `Pattern.zip`, put the Mesen-format `hires.txt` and its PNG
resources in `Pattern.hdpack` beside the game file. Open its Game settings,
enable **HD Texture Packs (Restart)**, and start the game. The experimental
renderer supports 1×–4× PNG tile and background replacements. Pack audio and
ROM patches are unavailable in this adapter. The settings apply per game,
and the library continues to use the original game file and save identity.
Missing or invalid packs fall back to ordinary NES graphics.

The FCEUmm host check generates an original tile sheet and verifies its actual
2× pixels, controller input, linked-resource rejection, and ordinary NES and
Famicom Disk System playback. Build FCEUmm and run
`tools/check-retro-session.py PATH_TO_FCEUMM --core-id fceumm`. Physical PS5
playback remains to be verified.

### Super Game Boy development builds

Super Game Boy uses the existing `NIGHTSHADE_ENABLE_MGBA` option and mGBA
artifact. Place compatible `.gb` or `.gbc` cartridges in `systems/sgb/games`,
or register an additional Super Game Boy folder. The game starts in the
Super Game Boy model with borders enabled. Per-game core settings can turn
the borders off on the next launch. Saves, states and settings are separate
from the regular Game Boy entry and from other profiles.

mGBA can start with its built-in boot routine. For players who use their own
BIOS dump, the optional file is `systems/sgb/bios/sgb_bios.bin`. The native
launcher check uses an original diagnostic cartridge and needs no BIOS file.

### VS. System development builds

Build Mesen with `tools/build-retro-core.py mesen`. For a native build, pass
`--platform ps5 --toolchain tools/retro-ps5.cmake` with the prepared SDK and
set `NIGHTSHADE_ENABLE_MESEN=ON` for the OpenGL build. To select a different
verified build directory, set `NIGHTSHADE_MESEN_BUILD` to the directory
containing the native object, build receipt and matching source archive.

Place `.nes`, `.zip` or `.7z` files in `systems/vs/games` or register a
VS. System folder. An archive must contain one matching cartridge. Nightshade
opens it in memory and leaves the archive in place. Mesen checks for VS.
System hardware when it loads the cartridge. L2 and R2 are the default coin
slot buttons. Per-game core settings can override the cabinet's DIP switches
or leave them at the title's defaults. VS. System uses the usual per-profile
save and settings folders. It needs no BIOS file.

### Satellaview development builds

Build the pinned Mesen-S core with `tools/build-retro-core.py mesens`.
For a native build, pass `--platform ps5 --toolchain tools/retro-ps5.cmake`
with the prepared SDK and set `NIGHTSHADE_ENABLE_MESENS=ON` for the OpenGL
build. `NIGHTSHADE_MESENS_BUILD` can select a verified native object, build
receipt and matching source archive in a different directory.

Put `.bs` memory packs and Satellaview-slotted `.sfc` or `.smc` cartridges
in `systems/satellaview/games` or a registered Satellaview folder. ZIP and
7z archives can contain one matching cartridge or memory pack. For `.bs`
files, add a user-supplied 1 MiB `BS-X.bin` to `systems/satellaview/bios`.
Nightshade checks the size, cartridge header and reset vector before opening
the pack. Slotted cartridges can load directly. Nightshade keeps SRAM and
memory-pack flash writes in the game's profile save directory and leaves the
original game or archive intact.

### PlayStation development builds

Build the pinned SwanStation core with `tools/build-retro-core.py swanstation`.
For a native build, pass `--platform ps5 --toolchain tools/retro-ps5.cmake`
and set `NIGHTSHADE_ENABLE_SWANSTATION=ON` for the OpenGL build. Use
`NIGHTSHADE_SWANSTATION_BUILD` to select another verified core build directory.

Put `.cue`, `.chd` or `.pbp` files in `systems/ps1/games` or a registered
PlayStation folder. A CUE sheet uses `BINARY` tracks in its own directory or
subdirectories. Keep the sheet and tracks together. Nightshade hashes the
disc and its referenced tracks in chunks at launch. Large disc images can take
longer to open. The emulator reads the original files by path, and a CUE track
appears in the library through its sheet. Nightshade opens the first disc in a
PBP and currently has no disc-swap controls.
Games that require SBI subchannel files are unsupported in this build.

The core runs with a CPU interpreter, a software renderer and one
Nightshade-managed memory card for each game and profile. It supports two
standard digital controllers. The bundled OpenBIOS supplies a fallback boot
ROM and has booted the original PlayStation diagnostic on PC. Optional
user-provided regional `scph5500.bin`, `scph5501.bin` or `scph5502.bin` files
belong in `systems/ps1/bios`.

### Master System and Game Gear development builds

Build the pinned Gearsystem core with `tools/build-retro-core.py gearsystem`.
For a native build, pass `--platform ps5 --toolchain tools/retro-ps5.cmake`
and set `NIGHTSHADE_ENABLE_GEARSYSTEM=ON` for the OpenGL build. Set
`NIGHTSHADE_GEARSYSTEM_BUILD` to select another verified native build directory.

Put `.sms` cartridges in `systems/mastersystem/games` and `.gg` cartridges in
`systems/gamegear/games`, or use registered folders for each system. A ZIP or
7z archive can contain one matching cartridge. Nightshade opens it in memory
and keeps the archive intact. Gearsystem supports two standard pads for Master
System and one for Game Gear. Options sends Master System Pause or Game Gear
Start. Saves and states stay with the selected game and player profile.
Cartridges start directly without separate firmware. Game Gear cable linking
is unavailable in this adapter. On Master System, loading a state restores FM
registers and restarts the synthesizer's oscillator and envelope phase.

### PC Engine development builds

Build the pinned Beetle PCE core with `tools/build-retro-core.py mednafen_pce`.
For a native build, pass `--platform ps5 --toolchain tools/retro-ps5.cmake`
and set `NIGHTSHADE_ENABLE_MEDNAFEN_PCE=ON` for the OpenGL build. Set
`NIGHTSHADE_MEDNAFEN_PCE_BUILD` to select another verified native build directory.

Put `.pce`, `.tg16`, or `.sgx` cartridges in `systems/pcengine/games` or a
registered PC Engine folder. A ZIP or 7z archive can contain one matching
cartridge. Cartridges start without a separate firmware file.

Place PC Engine CD `.cue` or `.chd` images in the same games folder. Use a CUE
with `BINARY` tracks beside the sheet or in its subfolders. CD games require a
user-provided 256 KiB System Card 3 image named `syscard3.pce` in
`systems/pcengine/bios`. Save states are tied to the disc and System Card
bytes used at launch. Battery saves stay with the game and profile. The core
reads disc and firmware files without modifying them.

### Game & Watch development builds

Build the pinned GW core with `tools/build-retro-core.py gw`. For a native
build, pass `--platform ps5 --toolchain tools/retro-ps5.cmake` and set
`NIGHTSHADE_ENABLE_GW=ON` for the OpenGL build. Set `NIGHTSHADE_GW_BUILD` to
select another verified native build directory.

Put `.mgw` simulator packages in `systems/gamewatch/games` or a registered
Game & Watch folder. A ZIP or 7z archive can contain one `.mgw`. Nightshade
loads the simulator and its assets from memory. The simulator uses the bundled
assets and the core's limited Lua libraries. The adapter passes two digital
controllers and the first controller's touchpad to compatible simulators.
Persistent game values are saved per game and profile. GW's pause menu offers
resume, game settings, and saving on return to the library.

### Genesis / Mega Drive and Sega CD development builds

Build the pinned BlastEm core with `tools/build-retro-core.py blastem`. For a
native build, pass `--platform ps5 --toolchain tools/retro-ps5.cmake` and set
`NIGHTSHADE_ENABLE_BLASTEM=ON` for the OpenGL build. Set
`NIGHTSHADE_BLASTEM_BUILD` to select another verified native build directory.
Both builds use the portable 68000 and Z80 interpreters.

Put `.md`, `.gen`, `.bin`, and `.smd` cartridges in `systems/genesis/games` or
a registered Genesis / Mega Drive folder. A ZIP or 7z archive may contain one
matching cartridge. Nightshade reads it into memory and leaves the archive in
place. The adapter supports two controllers, per-game settings, save states,
and battery saves by game and player profile.

Put Sega CD images in `systems/segacd/games` or a registered Sega CD folder.
Use CUE sheets with local BINARY Mode 1 and CD audio tracks, or CHD v5 images
of those same track types with CD LZMA, CD zlib or CD FLAC compression. For a
Zstandard CHD, use the original CUE and tracks or create a CHD with those
supported codecs. Place your 128 KiB BIOS in
`systems/segacd/bios` as `bios_CD_U.bin` for North America, `bios_CD_E.bin`
for Europe, or `bios_CD_J.bin` for Japan. Launch selects the disc's matching
BIOS. Each game and profile has its own internal backup RAM. Save states
are tied to the selected firmware and the contents of the disc.

### Neo Geo AES development builds

Build the pinned Geolith core with `tools/build-retro-core.py geolith`. For
the native build, pass `--platform ps5 --toolchain tools/retro-ps5.cmake` and
set `NIGHTSHADE_ENABLE_GEOLITH=ON` for the OpenGL build. Set
`NIGHTSHADE_GEOLITH_BUILD` to select another verified native build directory.

Put `.neo` AES cartridges in `systems/neogeo/games` or a registered Neo Geo
folder. A ZIP or 7z archive can contain one `.neo`. Put your `aes.zip` in
`systems/neogeo/bios`. It needs `000-lo.lo` and the BIOS selected by the
game's Region setting. Use `neo-po.bin` for Japan or `neo-epo.bin` for the
other regions. Both files are 128 KiB. Nightshade stores each cartridge's
memory card by game and player profile. Save states depend on the cartridge
and the loaded firmware.

### Sega Saturn development builds

Build the pinned Beetle Saturn core with
`tools/build-retro-core.py mednafen_saturn`. For the native build, pass
`--platform ps5 --toolchain tools/retro-ps5.cmake` and set
`NIGHTSHADE_ENABLE_MEDNAFEN_SATURN=ON` for the OpenGL build.
`NIGHTSHADE_MEDNAFEN_SATURN_BUILD` selects a verified native build directory.
The core uses software video and interpreter CPU and DSP execution.

Put Sega Saturn CUE or CHD images in `systems/saturn/games` or a registered
Saturn folder. Use BINARY CUE sheets with Mode 1 data and CD audio tracks, or
CHD v5 images. Place your 512 KiB BIOS in `systems/saturn/bios` as
`sega_101.bin` for Japan and NTSC Asia or `mpr-17933.bin` for other
regions. If automatic region detection chooses the wrong region, choose the
disc's region in Game Settings. Nightshade stores the internal backup RAM by
game and profile. Save states depend on the disc content and loaded firmware.

### Dreamcast development builds

Build the pinned Flycast core with `tools/build-retro-core.py flycast`. For
the native build, pass `--platform ps5 --toolchain tools/retro-ps5.cmake` and
set `NIGHTSHADE_ENABLE_FLYCAST=ON` for the OpenGL build.
`NIGHTSHADE_FLYCAST_BUILD` selects a verified native build directory.

Put compatible 32-bit SuperH Dreamcast homebrew `.elf` files in
`systems/dreamcast/games` or a registered Dreamcast folder. This build uses
emulated firmware and interprets the guest CPU. It offers two controller
ports and save states per game and profile. Disc images and VMU saves are
planned.

### Classic achievement development builds

Prepare the pinned rcheevos checkout with `python3 -B
tools/prepare-classic-achievements.py --checkout .deps/rcheevos --output
build/rcheevos-inputs --fetch`, then set `NIGHTSHADE_ENABLE_ACHIEVEMENTS=ON`
for the native OpenGL build. `NIGHTSHADE_RCHEEVOS_CHECKOUT` selects another
local checkout at the same pin. Configure verifies the Git source and patch
and keeps a matching archive in the native build's `rcheevos-inputs` directory.

Run `python3 -B tools/check-classic-achievements.py .deps/rcheevos` for the
local service fixture. Add `--fceumm PATH` for the real NES state check, or
pass `--achievement-source .deps/rcheevos` to the NES native presenter check.

### Experimental Virtual Boy core

Build the pinned Beetle VB core with `tools/build-retro-core.py mednafen_vb`
for the required target. Native builds use `--platform ps5 --toolchain tools/retro-ps5.cmake`
and a prepared native SDK. `NIGHTSHADE_ENABLE_MEDNAFEN_VB=ON` opts into the
core in an OpenGL development build. `NIGHTSHADE_MEDNAFEN_VB_BUILD` can select
another directory containing the native object, matching build receipt, and
source archive. The build checks their hashes and source revision before linking.
Virtual Boy cartridges use the `systems/virtualboy/games` folder and the usual
profile-specific save and settings directories. The right stick acts as the
second directional pad by default. Include the exact core archive and build
inputs with any distributed build containing it.

### Experimental Pokémon Mini core

Build the pinned PokeMini core with `tools/build-retro-core.py pokemini`. For
native development use `--platform ps5 --toolchain tools/retro-ps5.cmake`
with the prepared native SDK and set `NIGHTSHADE_ENABLE_POKEMINI=ON` in the
OpenGL build. `NIGHTSHADE_POKEMINI_BUILD` can select the directory containing
the native object, matching receipt and source archive.

Place `.min` cartridges in `systems/pokemini/games`. The core can use the
bundled FreeBIOS or a user-provided `systems/pokemini/bios/bios.min`.
Nightshade owns EEPROM writes and uses its per-game key and profile save
directory. When closing a game it collects the EEPROM after the emulated
power-off sequence. If the write fails in the pause menu, the player can
retry from the same session. Distribute matching core source and build inputs
with any binary that includes the core.

### Experimental PSP homebrew

The optional PPSSPP interpreter and software renderer run PSP-1000 user-mode
homebrew. Use an ELF file or a bootable PBP containing a plaintext ELF and an
empty disc-data section. The development adapter supports controller input
and the pause menu. Physical PS5 gameplay is pending.

The build pins PPSSPP v1.20.4, its submodules, and the offline homebrew patches.
Point `--deps-dir` at the pinned local Git checkouts to build offline. The core
checkout is `ppsspp-libretro` and the submodule checkouts are named under
`ppsspp-dependencies` as listed in `tools/retro-cores.json`.

```sh
python3 -B tools/build-retro-core.py ppsspp --platform ps5 --toolchain tools/retro-ps5.cmake
NIGHTSHADE_ENABLE_PPSSPP=ON tools/build-headless-native.sh --graphics
```

For a host check, use `python3 -B tools/build-retro-core.py ppsspp`. Generate the
original Signal Garden files with `python3 -B tools/write-psp-diagnostic.py PATH`
using Clang and LLD with MIPS support. Run `python3 -B tools/check-retro-session.py
CORE --core-id ppsspp --psp-elf PATH/signal-garden.elf` with the host library
and its adjacent receipt and archives. The check also opens the PBP beside the
ELF, or the file supplied with `--psp-pbp`. Include the pinned source archives
and patches with distributed copies of the core.

### Experimental Nintendo 3DS homebrew

The optional Azahar adapter runs standalone `.3dsx` homebrew using DynCom and
software video. The build includes a normal PS5 SDK link and import check. The
original Lantern Grove application passed the macOS session check. Physical PS5
playback is pending.

```sh
python3 tools/prepare-azahar-dev.py --cache PATH/azahar-cache --output PATH/azahar-sources
python3 tools/build-azahar-sdk.py build --closure PATH/azahar-sources --build-dir PATH/azahar-build \
  --output build/retro/azahar/ps5 --pie-script PATH/ps5-pie.ld
NIGHTSHADE_ENABLE_AZAHAR=ON tools/build-headless-native.sh --graphics
```

Set `PS5_PAYLOAD_SDK` to the native SDK used for the launcher. The optional core
uses its verified `source.tar`, build receipt, static object and SDK link probe.
Include the matching source and build inputs with a distributed build that
includes this adapter.

### PlayStation Vita homebrew

The Linux x86_64 assessment opens the original Ripple Lights application by its
Vita Library key, then runs it through the Nightshade libretro session. It checks
the 960×544 OpenGL frame, Cross input, cleanup, and return to the same Library
entry with the original media intact. The optional Pulse Beacon run also checks
the samples Nightshade receives from Vita3K. These diagnostics need no Vita
firmware. The opt-in Vita3K adapter passed the PS5 SDK build and link checks.
Console playback remains in development.

The optional adapter opens compatible homebrew VPKs and unpacked application
folders from the PlayStation Vita Library. Both forms require `eboot.bin` and
`sce_sys/param.sfo`. Regular assets can live in subfolders. The adapter stages
its own copy for each run and removes that copy at exit. The VPK limit is 8 MiB
with up to 32 MiB of uncompressed contents. Persistent game saves and save
states are unavailable in this adapter.

The DualSense touchpad sends up to two simultaneous front-screen contacts.
Hold the controller button mapped to Vita3K's L2 input while touching to send
the contacts to the rear touch panel. Touchpad click plus L1 opens the Nightshade
pause menu.

Build the diagnostic with [VitaSDK](https://docs.vitasdk.org/) and CMake.

```sh
cmake -S tools/vita-diagnostic -B build/vita-diagnostic \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" -DCMAKE_BUILD_TYPE=Release
cmake --build build/vita-diagnostic
```

On Linux, use Mesa EGL/OpenGL development libraries and the assessed x86_64
[Vita3K libretro build](https://buildbot.libretro.com/nightly/linux/x86_64/latest/)
from November 30, 2026, built from [core commit `5ca83a84`](https://github.com/WizzardSK/vita3k-libretro/tree/5ca83a84d636d7f35ea5091763d18e11af914d4d).
The check verifies the binary digest. It opens the diagnostic from a temporary
copy, uses temporary emulator storage, and removes the working directory on exit.

The host assessment disables CPU optimizations. The pinned core constructs an
ARMv7 Dynarmic JIT under either setting, and the interpreter fallback only logs
unsupported instructions. The current standalone upstream still constructs the
same backend. [Pinned CPU backend](https://github.com/WizzardSK/vita3k-libretro/blob/5ca83a84d636d7f35ea5091763d18e11af914d4d/vita3k/cpu/src/dynarmic_cpu.cpp),
[upstream CPU selection](https://github.com/Vita3K/Vita3K/blob/7e6959e42ff02081bf865ff8f2b151ffe67e73c5/vita3k/cpu/src/cpu.cpp).

```sh
mkdir -p build/vita-diagnostic/apps/ripple-lights
unzip -q build/vita-diagnostic/ripple-lights.vpk -d build/vita-diagnostic/apps/ripple-lights
EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 python3 -B tools/check-retro-session.py \
  /path/to/vita3k_libretro.so --core-id vita3k --vita-vpk build/vita-diagnostic/ripple-lights.vpk \
  --vita-folder build/vita-diagnostic/apps/ripple-lights
```

#### Portable CPU evaluation

The patched software interpreter ran the default optimized Ripple Lights ELF
from its VitaSDK entry to exit. The standalone diagnostic supplies its Vita
services and checks all pixels in three 960×544 framebuffers for idle, Cross
press, and release. The C guest-memory bridge also passed host checks, and the
freestanding x86-64 interpreter linked against the native PS5 SDK.

The optional Vita3K build connects the bridge to the actual CPU interface and
uses Vita3K's flat guest memory. Host component checks cover thread state,
service calls, stop requests, and the guest-return sentinel. The bridge-enabled
Linux x86-64 libretro core booted the original VPK through Nightshade with
firmware absent. It passed mapped Cross input, framebuffer change, storage
isolation, close and reopen, and frontend graphics state restoration. To check
audio with the bridge build, also pass
`--vita-audio-vpk build/vita-diagnostic/pulse-beacon.vpk`. The optional
`--vita-touch-vpk build/vita-diagnostic/touch-constellation.vpk` check observes
front and rear contacts through the original Touch Constellation application.
Native PS5 playback remains in development.

[Reproduce the guest run, bridge checks, host build, and PS5 SDK link](../tools/vita-interpreter-probe/README.md).

### Wii U homebrew host assessment

The Linux x86_64 test runs the original Prism Crossing application through the
Nightshade libretro session. It checks the 1280×720 OpenGL frame, button input,
and cleanup for both RPX and WUHB. The core uses a temporary copy of the selected
file and temporary Wii U storage. Native PS5 playback remains planned.

Build the diagnostic with [devkitPro and WUT](https://github.com/devkitPro/wut).

```sh
make -C tools/wiiu-diagnostic
```

Use Mesa EGL/OpenGL development libraries and the Linux x86_64
[ParaLLEl GX2 build artifact](https://github.com/libretro/parallel-gx2/actions/runs/45073875531/artifacts/14777863551)
from [core commit `58c6bf77`](https://github.com/libretro/parallel-gx2/tree/58c6bf7799fa175f3b919194bfcaf8eebbb5037f).
The test checks the binary digest and selects the PowerPC interpreter.

```sh
EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 python3 -B tools/check-retro-session.py \
  /path/to/parallel_gx2_libretro.so --core-id cemu --wiiu-rpx build/wiiu-diagnostic/prism-crossing.rpx \
  --wiiu-wuhb build/wiiu-diagnostic/prism-crossing.wuhb
```

The standalone Cemu SDK check cross-compiles the six PowerPC interpreter
sources and the diagnostic's interpreter-only configuration. Its PS5 ELF
links real scalar and paired-single arithmetic handlers with the ordinary
SDK. The Linux check runs the same handlers and verifies the resulting CPU
state. The standalone Wii U engine and console launch remain planned.

Use Clang/LLVM 18 on Linux x86-64, the ordinary PS5 SDK and application
PIE linker script, and the pacbrew 0.40.2 homebrew prefix for GLM and fmt
headers. The script verifies the three upstream source archives by SHA-256.
[Cemu source](https://codeload.github.com/cemu-project/Cemu/tar.gz/cc6fea125a5d4f559c662d13c5f4af0b6dd0876f) ·
[Boost 1.90.0](https://github.com/boostorg/boost/releases/download/boost-1.90.0/boost-1.90.0-b2-nodocs.tar.xz) ·
[Vulkan-Headers](https://codeload.github.com/KhronosGroup/Vulkan-Headers/tar.gz/01393c3df0e5285b54ee6527466513f9e614be94)

```sh
mkdir -p build
bash tools/wiiu-diagnostic/check-cemu-sdk.sh "$CEMU_ARCHIVE" "$BOOST_ARCHIVE" \
  "$VULKAN_HEADERS_ARCHIVE" "$PACBREW_PREFIX" "$PS5_PAYLOAD_SDK" \
  "$PS5_APPLICATION_PIE" build/wiiu-cemu-sdk
```

The Cemu Vulkan diagnostic compiles the real renderer and links its VideoOut
surface entry point with Nightshade's isolated Belladonna archive. The Linux
run uses the same Cemu Vulkan command tables with Mesa's software driver to
verify every pixel in a 32 × 24 RGBA image after a GPU clear and readback.
Console video and the complete standalone Wii U engine still require testing.

Use the same Linux compiler, SDK and pacbrew prefix, plus Mesa's Linux Vulkan
driver (`libvulkan_lvp.so`). Keep the six pinned source archives in one folder
with the names listed in `check-cemu-vulkan-sdk.sh`. The extra renderer inputs
are [ImGui](https://codeload.github.com/ocornut/imgui/tar.gz/f65bcf481ab34cd07d3909aab1479f409fa79f2f),
[glslang](https://codeload.github.com/KhronosGroup/glslang/tar.gz/1062752a891c95b2bfeed9e356562d88f9df84ac),
and [pugixml](https://github.com/zeux/pugixml/releases/download/v1.15/pugixml-1.15.tar.gz).

`RADV_TOOLS` is the pinned `mihawk-vulkan-review` checkout and `RADV_SDK` is
its SDK build with `libps5platform.a`. `ISOLATED_RADV` contains
`libvulkan_radeon.ps5.a` and its isolation manifest. `PS5_GL_SDK` points to
the frozen OpenGL SDK's `sdk` folder for the AGC interface.

```sh
bash tools/wiiu-diagnostic/check-cemu-vulkan-sdk.sh "$CEMU_SOURCE_ARCHIVES" \
  "$PACBREW_PREFIX" "$PS5_PAYLOAD_SDK" "$PS5_APPLICATION_PIE" \
  "$RADV_TOOLS" "$RADV_SDK" "$ISOLATED_RADV" "$PS5_GL_SDK" build/wiiu-cemu-vulkan
```

The standalone Cemu homebrew check loads the original Prism Crossing RPX with
Cemu's relocator and runs its PowerPC entry point through the CafeOS
interpreter. The check supplies single-threaded input and exit events and
reads both guest framebuffers after each flip. The Linux test expects the
idle, A press, and release colors and the text drawn by Cemu's OSScreen.
It then checks exit status and unloads the RPX. The SDK link retains the same
loader, interpreter and screen routines. This diagnostic accepts the audited
original RPX, SHA-256 `24839d6a8eb02062704fb167bf786c78a524655628f3af3a5ff52988311e1220`.

With the four Vulkan inputs, the same check uploads every actual TV and GamePad
flip to Vulkan and compares every GPU readback byte with guest memory. The
native link includes TV presentation through the Belladonna VideoOut swapchain.
The GamePad buffer is also uploaded and checked. Physical PS5 playback and
launch from the PS5 Library remain pending.

Use the Cemu, Boost, Vulkan-Headers and pugixml source archives listed above.
`PS5_ZLIB_PREFIX` contains the native `include/zlib.h` and `lib/libz.a`. The
Linux test links the host zlib development library.

```sh
bash tools/wiiu-diagnostic/check-cemu-homebrew-sdk.sh "$CEMU_SOURCE_ARCHIVES" \
  "$PACBREW_PREFIX" "$PS5_ZLIB_PREFIX" "$PS5_PAYLOAD_SDK" "$PS5_APPLICATION_PIE" \
  build/wiiu-diagnostic/prism-crossing.rpx build/wiiu-cemu-homebrew \
  "$RADV_TOOLS" "$RADV_SDK" "$ISOLATED_RADV" "$PS5_GL_SDK"
```

Omit the four Vulkan inputs to run the standalone CPU and guest framebuffer
check. The combined Linux test uses the Mesa lavapipe ICD, `libvulkan_lvp.so`.

On Linux, the host Library check can start that standalone build from a Wii U
Library selection. Put the original RPX or WUHB in an existing Library folder.
`--list` finds candidate homebrew entries with Nightshade's shared catalog.
Use the game's stable key from the list to select it for playback. Only the
audited Prism Crossing RPX is run. For WUHB the launcher reads the bounded
`code/root.rpx` entry. It stages the verified executable in a temporary folder,
starts Cemu with that folder as its working directory, and refreshes the
Library when the runtime exits. Set `JSON_INCLUDE` if the host JSON header is
outside the compiler's normal include directories.

```sh
python3 -B tools/check-wiiu-library.py --library /path/to/wiiu --list
python3 -B tools/check-wiiu-library.py --library /path/to/wiiu \
  --game-key nightshade-system:wiiu:local:prism-crossing.wuhb \
  --runtime build/wiiu-cemu-homebrew/cemu-homebrew-host --require-vulkan
```

### GameCube and Wii homebrew host assessment

The Library recognizes standalone `.dol` programs in their matching GameCube or
Wii folders. DOL files share a header format, so the Library checks the startup
instructions for the same Wii marker that Dolphin uses. The Linux x86_64 check
runs the original Lumen Ferry and Cloud Marker diagnostics through Nightshade's
libretro Session. It checks frames and controller input with the Cached
Interpreter, fast memory disabled, and temporary emulator storage. Cloud Marker
uses an emulated Wii Remote. Native PS5 playback remains planned for both systems.

Build the diagnostic with [devkitPPC, libogc and gamecube-tools](https://devkitpro.org/wiki/Getting_Started).

```sh
make -C tools/gamecube-diagnostic
make -C tools/wii-diagnostic
```

Use Mesa EGL/OpenGL development libraries, `libXi.so.6`, `libusb-1.0.so.0`, and
the Linux x86_64 [Dolphin libretro build](https://buildbot.libretro.com/nightly/linux/x86_64/latest/)
from [core commit `09b3ef04d0`](https://github.com/libretro/dolphin/tree/09b3ef04d08adc0b57ddc8a52e6366f95cf9de06).
The test checks that the core binary's SHA-256 is
`5b57b03eaefd1d69ca28fa35e3cf3971d96bfb67cc25f207e5ccc206e4531a34`.
If running in a container, allocate at least 256 MiB of shared memory for Dolphin.

```sh
EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 python3 -B tools/check-retro-session.py \
  /path/to/dolphin_libretro.so --core-id dolphin \
  --gamecube-dol build/gamecube-diagnostic/lumen-ferry.dol \
  --wii-dol build/wii-diagnostic/cloud-marker.dol
```

### PlayStation 2 homebrew host assessment

The Library recognizes R5900 `.elf` executables in the PlayStation 2 folder.
The macOS arm64 test runs the original Harbor Lights diagnostic through
Nightshade's libretro Session and checks the 640×448 picture, Cross input,
and graphics context restoration. The assessed Play! build provides its own
emulated system services. The test uses a temporary copy of the ELF and a
disposable home directory for Play!'s files. Native PS5 playback remains planned.

Build the diagnostic with [PS2SDK and gsKit](https://ps2dev.github.io/).

```sh
cmake -S tools/ps2-diagnostic -B build/ps2-diagnostic \
  -DCMAKE_TOOLCHAIN_FILE="$PS2SDK/ps2dev.cmake" -DCMAKE_BUILD_TYPE=Release
cmake --build build/ps2-diagnostic
```

Use the assessed macOS arm64 [Play! libretro build](https://buildbot.libretro.com/nightly/apple/osx/arm64/latest/)
from [core commit `1f272327`](https://github.com/jpd002/Play-/tree/1f27232772e484bfb79364b751b84f41f4c87481).
The check verifies the dylib's SHA-256
`9009a85445248cdad1963a5b21b3961612ad8f3ecb308e48c3c197155d03495a`.

```sh
python3 -B tools/check-retro-session.py /path/to/play_libretro.dylib --core-id play \
  --ps2-elf build/ps2-diagnostic/harbor-lights.elf
```

### iQue Player controller diagnostic

iQue Player playback remains planned. Nightshade lists a distinct ares iQue engine target.
The in-development ares model exposes the iQue Player CPU, Serial Interface and Joybus
controller path. Its full boot expects console-specific NAND, spare data and keystore inputs.
[ares iQue Player pull request](https://github.com/ares-emulator/ares/pull/1731).

The host diagnostic starts an original MIPS guest in the iQue model's emulated RAM. The
guest submits a Joybus request through the Serial Interface, waits for both DMA transfers
and records the reply header, buttons and stick data in RAM. The runner checks neutral,
A with full right stick, and release. It also confirms that the ordinary Nintendo 64
model has no iQue Power input. The diagnostic uses empty in-memory media and covers
controller polling only. Nightshade launch, video, audio and console playback still need
verification.

Run with Python 3.12, Clang and `llvm-objcopy`. The pinned revision uses x86-64 intrinsics.
On Apple Silicon, the host probe runs under Rosetta. Download the
[pinned ares source archive](https://codeload.github.com/Jhynjhiruu/ares/tar.gz/9afe45c7ab28ae0f29489c3cb249308e72887240)
and run the diagnostic from the checkout. The runner checks the archive's SHA-256 before
building the probe in a temporary directory.

```sh
python3.12 -B tools/check-ique-controller.py /path/to/ares-source.tar.gz
```

## Host tools

`make toolchain` checks them: `clang-18`, `lld-18` and the LLVM 18 tools, `cmake`, `ninja`,
`ccache`, `make`, `nasm`, `meson`, `rsync`, `git`, `glslangValidator`, `spirv-val`, `bison`,
`flex`, `curl`, `wget`, `unzip`, and Python 3.11 or later with `venv`, `mako` and `yaml`.

**Nix shell.** With the [Nix](https://nixos.org/download/) package manager, `shell.nix` provides all of these tools (LLVM 18 and 21, Meson, CMake, Ninja and the rest): `nix-shell shell.nix --run "make"`.

RADV's host tools (`mesa_clc`, `vtn_bindgen2`) are built against the host's LLVM 21: its
development files, Clang 21 libraries, libclc and the SPIR-V LLVM translator. The Payload SDK's
`prospero-*` wrappers (the RADV build and the final link) use `$LLVM_CONFIG`, else the newest of
LLVM 21 to 15 that is installed: the releases are linked with LLD 21. On Ubuntu 26.04 every
package the release build needs is listed in `tools/ci/ubuntu-packages.txt`:

```bash
sudo apt install --no-install-recommends $(grep -v '^#' tools/ci/ubuntu-packages.txt)
```

## Crash reports

When the app crashes it writes `crash-YYYYMMDD-HHMMSS.txt` to its logs folder
(`/data/prosperoeden/logs`), starts again and says on the home screen where the report is
(`headless/crash_report.h`). When the GPU stopped responding (`VK_ERROR_DEVICE_LOST`) it closes
instead: an app started again would find the GPU still stuck. At the next start that run's logs are moved beside the report
(`-stderr.log`, `-heap.log`, `-eden_log.txt`); the five newest reports are kept.

The report lists addresses as `eboot+0x...`. Use the crash symbol map from the
same build to add function names to the report.

```bash
python3 tools/symbolize-crash.py crash-20261001-121314.txt build/symbols/Nightshade-v1.000.040.symmap.gz
```

The tool checks the report's version and code size against the map. A report
with a build ID also requires that ID to match. Older reports without one
get a warning even when the version and code size match. Map output retains
`?` on addresses found by scanning the stack because the map does not contain
the instructions needed to check them.

For source filenames and line numbers, pass the unstripped ELF from the same
build to the same tool. The ELF also lets the tool check whether an address
found on the stack follows a call instruction.

```bash
python3 tools/symbolize-crash.py crash-20261001-121314.txt build/symbols/Nightshade-v1.000.040.elf
```

`make release` copies the unstripped executable and writes its compressed
symbol map to `build/symbols/`. To generate a map for a local build, pass the
numeric app version from the crash report.

```bash
python3 tools/symbolize-crash.py --make-map build/headless-native/llvm-pie.elf 01.000.040 Nightshade-v1.000.040.symmap.gz
```

`make test` checks the report on the host (`tools/check-crash-report.py`). A development build
crashes on request, to try it on a console: write `segv`, `thread`, `abort` or `throw` to
`crash-app.txt` in the app folder.

## Release workflow

`.github/workflows/release.yml` runs `tools/ci/build-release.sh` (`make release`) on a
GitHub-hosted runner (`ubuntu-24.04`), without a container. Ubuntu 24.04 lacks part of what the
build needs, so `tools/ci/setup-ubuntu-24.04.sh` installs the packages in
`tools/ci/ubuntu-24.04-packages.txt` with LLVM 21 from apt.llvm.org (the same LLVM versions as a
build on your own machine), Meson from PyPI, and builds the SPIR-V LLVM translator for LLVM 21
from source (kept in a cache); CMake is the runner's own. The workflow first deletes SDKs the
runner image carries (.NET, Android, GHC, parts of the tool cache) for
disk space, and builds with as many jobs as the runner has cores (`JOBS`, and `RADV_BUILD_JOBS`
for RADV, whose build otherwise runs 24).

Between runs it caches the downloads (`PROSPEROEDEN_DEPS_CACHE`, keyed on `tools/deps.json`),
ccache, and the built RADV driver with the SDK it is linked with (keyed on its pins and build
scripts), so a later run compiles mostly what changed and takes about ten minutes. A run without
these caches builds everything on four cores and takes about an hour. Should a build ever reach
the build step's limit (315 minutes), ccache is still saved, and running the workflow again
continues from there. A pull request starts from `main`'s caches and, when it builds, saves no
ccache of its own.

GitHub drops a cache that nobody used for a week, and the build of a tag or of a pull request can
use only the caches of `main`. So `main` is built by itself every night: a release's build then
compiles only what was merged since the night before. For a run that finds no ccache at
all there is a second source: `ccache-u24.tar`, a file of the `build-cache` release, which it
downloads. To replace it, start the workflow on `main` by hand with "snapshot" ticked;
`.github/workflows/build-cache.yml` then publishes that run's ccache.

`tools/ci/build-release.sh` still accepts `EDEN_DEV_CHECKOUT` (a development checkout whose
dependencies are reused instead of fetched) for a build on your own machine.

- **Pull request** (by itself, at every push to it) and **manual run** (Actions > Release build >
  Run workflow): builds the release files, checks the ZIP (intact, `eboot.bin` present, every
  entry stored as 0777) and keeps `dist/` (the ZIP, `SHA256SUMS` and `release-notes.md`) as a
  7-day artifact. Nothing is published. A push to
  `main` builds nothing; `main` is built the same way every night, to keep the caches a
  release's build starts from. The artifact is `ProsperoEden`; for
  a pull request it is `ProsperoEden-PR<number>-<commit>`, with the first seven characters of
  the pull request's own head commit. A newer push to a pull request, or a newer manual or
  nightly run on the same branch, cancels the run in progress.
- **Tag `vX.Y.Z`** (by itself, when the tag is pushed): builds and checks them the same way, checks that the tag matches the package
  version, and publishes a pre-release with the ZIP and `SHA256SUMS` (a second job). The release notes come from the "vX.Y.Z" section of [the changelog](CHANGELOG.md).
- Every run also keeps `build/symbols/` as an artifact with `-symbols` after the name.
  The unstripped ELF and its compressed symbol map are kept for 90 days for a tag
  and 7 days otherwise.
- A tag's or a manual run's ZIP is attested (signed build provenance): a release ZIP built by
  the workflow can be checked with
  `gh attestation verify Nightshade-vX.Y.Z.zip -R Oliv3rmoon/Nightshade` (GitHub
  CLI). This covers releases built by GitHub Actions from now on (after v1.000.090), not
  earlier ones.

A release is made by pushing the tag: the workflow builds, attests and publishes the ZIP and
`SHA256SUMS`. Do not attach files to a release by hand. With no release for the tag, the workflow
creates it. A release that already exists without a ZIP (notes written in advance, or a draft)
gets the workflow's ZIP and `SHA256SUMS`, and keeps its title and notes. A release that already
has a ZIP keeps its files (the catalog at homebrew.page records each release ZIP's checksum, so
a published ZIP is never replaced): the run ends successfully with a warning that those files
were not published by it and may have no attestation.

To cut a release:

1. Bump `contentVersion` in `sce_sys/param.json` (the launcher is built with it, and the package
   carries the file).
2. Add the version's section at the top of [the changelog](CHANGELOG.md), and name the version as the
   current release in the README.
3. Test the build on a console.
4. Push a `vX.Y.Z` tag.
5. Keep the ELF and compressed symbol map from the published build. Download
   the tag run's `ProsperoEden-symbols` artifact before it expires.
6. For builds that ask a GitHub repository's releases (`EDEN_UPDATE_REPOSITORY`): the workflow
   publishes a pre-release, which they are not offered. Once it is tested, edit the release on
   GitHub and make it the latest release (not a pre-release); from then on they offer it.
