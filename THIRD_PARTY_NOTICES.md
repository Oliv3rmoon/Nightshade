# Third-party notices

ProsperoEden is licensed under GPL-3.0-or-later (see [LICENSE](LICENSE)). It
builds on the following projects, each under its own license.

## Launcher, catalog, and diagnostics source notices

- **[PlayTendoh](https://github.com/premohq/PlayTendoh)** by premohq and
  contributors, GPL-3.0-or-later. The following adaptations use source from
  [404d32e20a9d418aecf64cfe1038e067ba2bb421](https://github.com/premohq/PlayTendoh/commit/404d32e20a9d418aecf64cfe1038e067ba2bb421):
  - `port/app/media_folders.h` in `headless/systems/frontend_media.h`.
  - The disc header probe from `port/retro/library.cpp` in
    `headless/systems/optical_disc.h`.
  - Classic archive extension rules and the bounded ZIP filename probe from
    `port/retro/library.cpp` in `headless/systems/catalog.cpp`, originating in
    [2c4c55126ffdc24f27f01ee66bb07d3b8adc91e8](https://github.com/premohq/PlayTendoh/commit/2c4c55126ffdc24f27f01ee66bb07d3b8adc91e8).
  - Folder containment and registered-root precedence from
    [`port/app/found_folders.h`](https://github.com/premohq/PlayTendoh/blob/7814ac7c9fab8f8675e74f7112b3e24d67790d81/port/app/found_folders.h)
    adapted in `headless/systems/discovery.cpp`.
  - Incremental ROM header checks and the cache record layout from
    [`port/app/discovery.cpp`](https://github.com/premohq/PlayTendoh/blob/2da3a423ebdd353d4c7eafa3acc7822686a70722/port/app/discovery.cpp)
    adapted in `headless/systems/probe_cache.h`, `headless/systems/catalog.cpp`,
    and `headless/prosperoeden/eden_services.cpp`.
  - Case-insensitive Wii U folder lookup from
    `patches/cemu/0053-PS5-a-game-whose-Code-Content-and-Meta-have-capitals.patch`
    in `headless/systems/catalog.cpp`.
  - Accessibility rules from `port/app/menu_access.h` and
    `port/app/menu_canvas.h` in `headless/systems/pause_menu_access.h` and
    `headless/systems/native_session.cpp`.
  - Symbol parsing and function-range lookup in `tools/symbolize-crash.py`, adapted from
    [`tools/triage/symbols.py` at `1bd959a97f74f41cfbe73b754863f63d4da2dcb6`](https://github.com/premohq/PlayTendoh/blob/1bd959a97f74f41cfbe73b754863f63d4da2dcb6/tools/triage/symbols.py).
  - The heap-backed HQX filter table in `tools/retro-patches/mesen-hqx-lazy-table.patch`, from
    [the Mesen HQX patch at `3bdea3d0be61f9f3ef7982f8df7b1b2fd616f29b`](https://github.com/premohq/PlayTendoh/blob/3bdea3d0be61f9f3ef7982f8df7b1b2fd616f29b/patches/libretro/Mesen/0001-HQX-its-RGB-to-YUV-table-on-the-heap.patch).
  - The corresponding heap-backed HQX table in Mesen-S, from
    [the Mesen-S HQX patch at `3bdea3d0be61f9f3ef7982f8df7b1b2fd616f29b`](https://github.com/premohq/PlayTendoh/blob/3bdea3d0be61f9f3ef7982f8df7b1b2fd616f29b/patches/libretro/Mesen-S/0001-HQX-its-RGB-to-YUV-table-on-the-heap.patch).
  Nightshade modified these sources through 30 November 2026. The adaptations
  are distributed under GPL-3.0-or-later with the notice in [LICENSE](LICENSE).

## Emulator

- **[PokeMini](https://github.com/libretro/PokeMini)** by JustBurn and
  contributors, GPL-3.0-or-later. The optional Pokémon Mini adapter uses the
  revision and Nightshade patches pinned in `tools/retro-cores.json`.
  Preserve `LICENSE`, source notices, the bundled libretro-common notices,
  and Team Pokeme's FreeBIOS source and notices. Corresponding Source includes
  the exact upstream archive, patches and build inputs.
- **[Beetle VB](https://github.com/libretro/beetle-vb-libretro)**, based on
  Mednafen, GPL-2.0-or-later. The optional Virtual Boy adapter builds the
  revision pinned in `tools/retro-cores.json`. Preserve `COPYING`, the Mednafen
  and libretro source notices, and the bundled library notices. Corresponding
  Source for a build containing this core includes the exact source archive
  and build scripts.
- **[Mupen64Plus-Next](https://github.com/libretro/mupen64plus-libretro-nx)**,
  GPL-2.0-or-later. The optional Nintendo 64 adapter builds the revision pinned
  in `tools/retro-cores.json` with Nightshade's patches. Preserve `LICENSE`,
  `GLideN64/LICENSE`, the bundled notices under `GLideN64/licenses`, and the
  notices included in the remaining source files. Corresponding Source for a build
  containing this core includes the exact archive, pinned patches and build scripts.
- **[melonDS DS](https://github.com/JesseTG/melonds-ds)** by Jesse Talavera-Greenberg
  and contributors, and **[melonDS](https://github.com/melonDS-emu/melonDS)** by the
  melonDS team, GPL-3.0-or-later. The experimental DS adapter pins the frontend
  and eleven dependencies, including its melonDS fork, in
  `tools/retro-cores.json`. Retain their complete notices, the core's generated
  `melondsds-LICENSE.txt`, and the upstream bundled FreeBIOS, Dolphin, FatFs,
  Teakra, tiny-AES, libslirp, libretro-common, GLM, fmt, pntr, yamc, span-lite,
  date, zlib, embed-binaries, stb and font notices. The matching source must
  include every pinned dependency archive and the Nightshade patches/build
  recipes. Native inclusion is opt-in; host tests and cross-compilation do not
  establish compatibility or performance on a PS5.
- **[bsnes](https://github.com/libretro/bsnes-libretro)**, copyright 2004-2020
  byuu and contributors, GPL-3.0-or-later. The experimental SNES backend uses the
  exact revision and Nightshade patches recorded in `tools/retro-cores.json`.
  Preserve `LICENSE.txt`, `GPLv3.txt`, and all bundled notices, including the ISC
  notices for libco/nall and the Expat license for the bundled SameBoy core
  (copyright 2015-2025 Lior Halphon, `bsnes/gb/LICENSE`). Include the unmodified
  source archive, patches and build recipes in its matching source distribution.
  This adapter currently enables SNES only; the bundled SGB implementation is not
  exposed as a supported Nightshade system.
- **[Mesen-S](https://github.com/libretro/Mesen-S)** by M. Bibaud (Sour) and
  contributors, GPL-3.0-or-later. The optional Satellaview adapter uses the
  pinned revision and Nightshade patches in `tools/retro-cores.json`. Keep its
  `LICENSE`, source copyright notices, and bundled licenses, including the
  LGPL-2.1-or-later HQX notice. Distribute the matching source archive, patches
  and build inputs with any binary that includes it.
- **[Mesen](https://github.com/libretro/Mesen)** by M. Bibaud (Sour) and
  contributors, GPL-3.0-or-later. The optional VS. System adapter uses the source
  revision and patches recorded in `tools/retro-cores.json`. Distribute its exact
  source archive and build inputs with builds that include it. Preserve `LICENSE`,
  source copyright notices and notices for bundled components, including the
  LGPL-2.1-or-later notice on the bundled HQX filter.
- **[FCEUmm](https://github.com/libretro/libretro-fceumm)**, based on FCE Ultra by
  Bero and Xodnizel, maintained by the FCEUmm/libretro contributors, GPL-2.0-or-later.
  The experimental NES/FDS backend uses the source pinned in `tools/retro-cores.json`
  with the recorded Nightshade save-lifetime patch in `tools/retro-patches`.
  Retain `Copying`, the source copyright headers, the NES NTSC filter's LGPL notice,
  and the bundled libretro-common notices in the matching source/build distribution.
- **[libretro API](https://github.com/libretro/libretro-common)** header, copyright
  2010-2024 The RetroArch team, MIT-style license included in
  `third_party/libretro/libretro.h`. Its exact source is recorded beside it.
- **[mGBA](https://github.com/libretro/mgba)** by endrift and contributors,
  MPL-2.0, is the direct upstream input for the in-development Game Boy, Game Boy
  Color and Game Boy Advance backend. Its source revision is pinned in
  `tools/retro-cores.json`. Keep its `LICENSE` and bundled dependencies' notices
  with any build that includes it, and include the matching core source/build
  inputs in the release source bundle. Native inclusion remains opt-in while
  hardware qualification is incomplete.

- **[Eden](https://github.com/eden-emulator/mirror)**, GPL-3.0-or-later. The emulator core, built
  from the commit pinned in `UPSTREAM.json`, together with the dependencies Eden
  fetches and pins itself: Dynarmic, Boost, fmt, xbyak, zstd, lz4, Opus, SDL3,
  simpleini, sirit, SPIRV-Headers, Vulkan-Headers, Vulkan-Utility-Libraries,
  Vulkan Memory Allocator, ENet, frozen, cpp-httplib, nlohmann/json, and the time
  zone data. Each keeps its upstream license.
- **[bf39l/ProsperoEden](https://github.com/bf39l/ProsperoEden)**,
  GPL-3.0-or-later (`Oliv3rmoon/Nightshade#6`). Stability fixes adapted into
  Nightshade's Eden patch series (`tools/eden-patches/24..47-*.diff`), texture
  GC download prefetch accounting (`headless/vulkan_gc_downloads.inc`), shader
  cache validation (`headless/shader_cache_reader.inc`), and guest panic
  recovery/diagnostics (`headless/guest_fault.h`).
- **[zbic](https://github.com/kinnay/zbic)** by Yannik Marchand (kinnay), one of the packages
  Eden's build fetches at the commit Eden pins: Atmosphère's ZBIC variant of zstd 1.5.7
  (`src/zstd.c`, `zstd.h`, `zstd_errors.h`). The binary interpolative coding of its entropy tables
  is the [Atmosphère-NX](https://github.com/Atmosphere-NX/Atmosphere) project's; the zstd files are
  Meta Platforms' and, as their headers state, licensed under the BSD license or GPLv2 at the
  user's option (the zbic repository itself is GPL-2.0). Eden's `src/common/zbic_compression.cpp`
  builds them in to decode the ZBIC-compressed NSO segments of games for Switch system software
  22.0.0 and later. The checks (`tools/nso_files.py`) also build its encoder to make test files;
  that is not part of the app.
- **[FFmpeg](https://ffmpeg.org)**, LGPL-2.1-or-later. Built from Eden's pinned
  source with only the H.264, VP8 and VP9 decoders.
- **[OpenSSL](https://www.openssl.org)**, Apache-2.0, and
  **[zlib](https://zlib.net)**, zlib license. Taken from the
  [pacbrew](https://github.com/ps5-payload-dev/pacbrew-repo) PS5 packages.
- **[curl](https://curl.se)** (libcurl), curl license, and
  **[libpsl](https://github.com/rockdaboot/libpsl)**, MIT. From the same pacbrew
  packages; the update check uses them.
- **[PS5 Native App Boilerplate](https://github.com/blackbearreloaded/ps5-native-app-boilerplate)**,
  GPL-3.0-or-later. Its update check and self-update kit (`headless/update_check`),
  its self-update helper (`headless/self_update_helper`, built into `self-updater.elf`)
  and `tools/validate-loader-elf.py`.
- **[miniz](https://github.com/richgel999/miniz)** 3.0.2, MIT, unmodified in
  `third_party/miniz` with its `LICENSE`. The self-update helper reads release
  ZIPs with it; the app uses it for save sync and classic ROM ZIPs.
- **[LZMA SDK 26.06](https://www.7-zip.org/sdk.html)** by Igor Pavlov, public
  domain. The 7z ROM reader links the unmodified C decoder subset in
  `third_party/lzma_sdk`. The upstream notice and verified source archive
  details are included in that directory.
- **[QR Code generator library](https://github.com/nayuki/QR-Code-generator)** (C), MIT,
  unmodified in `third_party/qrcodegen` with its `LICENSE`. The launcher draws the QR code
  of a save sync's pairing with it.
- **LLVM compiler-rt** `emutls.c`, Apache-2.0 WITH LLVM-exception.

## Graphics

- **[Belladonna](https://github.com/Oliv3rmoon/Belladonna)** (`26240a3718c350ed2b7b8622ccc70e12f04b34cf`, 1.0.1) by
  Oliv3rmoon. Nightshade's fork of Mihawk's PS5 Mesa (RADV, mainly MIT) and its
  PS5 platform layer (GPL-3.0-or-later). Pinned in `tools/deps.json`, carried as
  `tools/driver-sources/belladonna-1.0.1-26240a3.bundle` on top of public commit
  `bd34ec1aff7e26f88010bb359b1fcec46577e9fd` (the same commits are on Belladonna's
  `nightshade` branch), and delivered alongside releases as
  `Belladonna-1.0.1-26240a3-source.tar.zst`.
- **[PS5 Mesa](https://github.com/mihawk-99/PS5_Mesa)** and
  **[PS5 Vulkan](https://github.com/mihawk-99/PS5_Vulkan)** by Mihawk. The
  RADV Vulkan driver (Mesa, mainly MIT) and its PS5 link recipe and platform
  layer (GPL-3.0-or-later).
- **[ps5-vulkan](https://github.com/mpereiraesaa/ps5-vulkan)** by mpereiraesaa,
  an experimental Vulkan graphics and compute API for native PS5 homebrew.
- **[ps5-opengl](https://github.com/blackbearreloaded/ps5-opengl)**,
  GPL-3.0-or-later, which includes Mesa components under their own licenses.
  `third_party/app_heap.c` comes from it.
- **[bcdec](https://github.com/iOrange/bcdec)** by Sergii "iOrange" Kudlai, MIT or public
  domain, unmodified in `third_party/bcdec` with its `LICENSE`. Decodes the BC7 blocks of a
  DDS wallpaper into pixels (docs/WALLPAPERS.md).

## Platform and interface

- **[PS5 Payload SDK](https://github.com/ps5-payload-dev/sdk)** by John
  Törnblom (ps5-payload-dev).
- **[PS5 Native App Boilerplate](https://github.com/blackbearreloaded/ps5-native-app-boilerplate)**,
  GPL-3.0-or-later. The native app runtime and packaging tool. Its packaging
  tool translates parts of SvenGDK's
  [SharpProspero](https://github.com/SvenGDK/SharpProspero).
- **[PS5-Lapy-JB-Daemon](https://github.com/ArkSama/PS5-Lapy-JB-Daemon)** by
  ArkSama, with the cooperative owned-root design from
  **[mpereiraesaa's fork](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon)** and the pinned
  **[ProsperoEden compatibility fork](https://github.com/blackbearreloaded/PS5-Lapy-JB-Daemon)**.
  Lapy is MIT licensed; its shared protocol header is LGPL-2.1-or-later.
  ProsperoEden pins the fork, invokes its unmodified exact-title helper build,
  verifies its generated manifest and bundles the helper ELF with its license.
- **[ps5log](https://github.com/mpereiraesaa/ps5-agc-gears/tree/1ae1f9182abd2770c131b97419034fb85173c2dc/native/ps5log)**,
  GPL-3.0-or-later. The pinned single-header logging client used as an upstream
  Lapy helper build input.
- **[PS5 RetroArch](https://github.com/mihawk-99/PS5_RetroArch)** by Mihawk,
  GPL-3.0-or-later. Nightshade's launch payload (`headless/app_launch/main.c`, which opens an app
  from Settings > Apps once Nightshade has closed) is based on its Game Forwarder's launch payload
  (`forwarder/launch.c`): the wait for the calling app to close and the two launch calls are his.
- **[ProsperoPuzzles](https://github.com/blackbearreloaded/ProsperoPuzzles)**,
  GPL-3.0-or-later. The launcher's drawing, text, animation and sound code
  (`headless/prosperoeden/pe`) started there.
- **[ps5-homebrew-ui](https://github.com/blackbearreloaded/ps5-homebrew-ui)**,
  GPL-3.0-or-later. The launcher's themes start from its theme recipes: its
  theme table (`src/ui/theme.cpp`) is compiled into the launcher. Fetched at
  the commit pinned in `tools/deps.json`.
- **Montserrat** by Julieta Ulanovsky and contributors, SIL Open Font License
  1.1 (`third_party/fonts`). The launcher's font is baked from Montserrat Medium.
- **[HarfBuzz](https://github.com/harfbuzz/harfbuzz)**, "Old MIT" license (its
  `COPYING` file). Shapes the launcher's text in the scripts that need it, such
  as Thai and Arabic. Fetched at the release pinned in `tools/deps.json`.
- **[stb](https://github.com/nothings/stb)** by Sean Barrett, MIT or public
  domain (`tools/launcher/stb` and `third_party/stb`). `stb_truetype` bakes the launcher's font and,
  in the app, reads the console's system fonts for the scripts Montserrat does
  not have. `stb_image` (`third_party/stb`) reads the wallpaper images in the app.
  `stb_image_write` saves the PC previews and is not part of the app.
- The launcher's sound effects were generated with
  [ElevenLabs](https://elevenlabs.io) and edited for this project.
- `third_party/ps5_pad.hpp` and `third_party/native_audio.hpp` are this
  project's own platform declarations, GPL-3.0-or-later.

## Thanks

ProsperoEden exists thanks to the Eden maintainers and contributors, Mihawk,
mpereiraesaa, John Törnblom, SvenGDK, and the whole PS5 homebrew community.

## Lua 5.4.9

Embedded launcher scripting runtime. Copyright Lua.org, PUC-Rio. MIT license; see `third_party/lua/LICENSE.txt`. Source and checksum: `third_party/lua/SOURCE.json`.
