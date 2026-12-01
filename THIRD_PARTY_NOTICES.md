# Third-party notices

ProsperoEden is licensed under GPL-3.0-or-later (see [LICENSE](LICENSE)). It
builds on the following projects, each under its own license.

## Launcher, catalog, filters, and diagnostics

Portions copyright the PlayTendoh contributors. Nightshade modified these
portions through 1 December 2026. They are distributed under GPL-3.0-or-later.
See [LICENSE](LICENSE) for the license and warranty terms.

## Emulator

- **[Cemu](https://github.com/cemu-project/Cemu)**, MPL-2.0. The standalone
  PowerPC interpreter and Vulkan diagnostics use pinned Cemu source and the
  PS5 platform changes recorded in the patches under `tools/wiiu-diagnostic`.
  The Vulkan provider adapter also retains its MPL-2.0 notice.
  Preserve the Cemu `LICENSE.txt`, file notices, and build inputs when
  distributing a diagnostic binary.
- **[Vita3K-libretro](https://github.com/WizzardSK/vita3k-libretro)**, based on
  Vita3K, GPL-2.0-or-later. The experimental host CPU adapter uses the pinned
  libretro source and its recursive dependencies. It uses a modified
  **[touchhle-arm-interpreter](https://github.com/moleworld-dev/touchhle-arm-interpreter)**,
  MPL-2.0. The revisions and patches are recorded in
  `tools/vita-interpreter-probe`. Preserve the Vita3K `COPYING.txt` file and
  bundled notices, and the interpreter `LICENSE` file and file notices.
  Include the matching source, patches and build inputs when distributing a
  binary that includes the adapter or interpreter.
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
- **[SwanStation](https://github.com/libretro/swanstation)** by the SwanStation
  and DuckStation contributors, GPL-3.0-only. The optional PlayStation adapter uses
  the revision and Nightshade patches recorded in `tools/retro-cores.json`.
  Preserve `LICENSE`, source copyright notices and notices for bundled
  dependencies. The bundled OpenBIOS is MIT-licensed, copyright 2019 the
  PCSX-Redux authors. Preserve `dep/openbios/LICENSE.txt` and its source.
  The PS5 portability work draws on the public Mandrake build at
  [`14431b0a`](https://github.com/Oliv3rmoon/Mandrake/tree/14431b0a026041fdd4dfe280ba8cc57ca315ea77),
  including `tools/patches/SSPS5.patch`, `tools/swanstation-archive.mk` and
  `tools/build-swanstation.sh`.
  Distribute the matching core source archive, patches and build inputs with
  builds that include the core.
- **[Gearsystem](https://github.com/drhelius/Gearsystem)** by Ignacio Sánchez
  and contributors, GPL-3.0-or-later. The optional Master System and Game Gear
  adapter uses the pin and patches in `tools/retro-cores.json`. Keep `LICENSE`
  and the source notices, including Shay Green's LGPL-2.1-or-later Blip_Buffer
  and Sms_Apu, his GPL-2.0-or-later Stereo_Buffer, and the MIT notices in miniz.
  Its YM2413 audio uses the separately pinned
  [emu2413](https://github.com/digital-sound-antiques/emu2413) by Mitsutaka
  Okazaki, MIT. Include both pins' matching source, patches, and build recipes
  with builds that include the core.
- **[Beetle PCE](https://github.com/libretro/beetle-pce-libretro)** by the
  Mednafen and libretro contributors, GPL-2.0-or-later. The optional PC Engine
  adapter uses the pin and patches in `tools/retro-cores.json`. Preserve
  `COPYING` and the bundled libretro-common, libchdr, LZMA, zstd, zlib and Tremor
  license notices. Distribute the matching core source archive and build inputs
  with builds that include the core.
- **[GW Libretro](https://github.com/libretro/gw-libretro)** by André Leiradella
  and contributors, zlib. The optional Game & Watch simulator adapter uses
  the pin and patches in `tools/retro-cores.json`. Keep `LICENSE` and the
  bundled gwlua, gwrom, RetroLuxury, and bzip2 notices. The compiled interpreter
  uses the separately pinned [Lua 5.3.6](https://www.lua.org/versions.html#5.3)
  sources under the MIT license in `lua.h`. Keep both pins' matching source and
  build inputs. Nightshade includes its own diagnostic game in the test sources.
- **[BlastEm](https://github.com/libretro/blastem)** by Mike Pavone and
  contributors, GPL-3.0-or-later. The optional Genesis / Mega Drive and Sega CD
  adapter uses the revision and patches in `tools/retro-cores.json`. Preserve
  `COPYING` and the bundled libchdr, LZMA and zlib notices. Distribute the
  matching source archive, patches, and build inputs with builds that include
  the core.
- **[Geolith](https://github.com/libretro/geolith-libretro)**, BSD-3-Clause.
  The Neo Geo AES adapter uses the revision and patches in
  `tools/retro-cores.json`. Preserve `LICENSE` and the bundled Musashi, Z80,
  YMFM, Speex, miniz and libretro-common notices. Include the matching source
  archive, patches and build inputs with builds that include the core.
- **[Beetle Saturn](https://github.com/libretro/beetle-saturn-libretro)**,
  GPL-2.0-or-later. The Sega Saturn adapter uses the revision and patches in
  `tools/retro-cores.json`. Preserve `COPYING`, `mednafen/tremor/COPYING`
  and the bundled libretro-common and disc-codec notices. Distribute the
  matching source archive, patches and build inputs with builds that include
  the core.
- **[Flycast](https://github.com/flyinghead/flycast)** by the Flycast contributors,
  GPL-2.0-or-later. The Dreamcast homebrew adapter uses the pin and patches
  in `tools/retro-cores.json`. Preserve `LICENSE` and the notices for Flycast
  and its bundled libraries. Preserve the separately pinned libchdr
  `LICENSE.txt` (BSD-3-Clause) and its Zlib, Zstandard and LZMA notices.
  Include both pinned source archives, patches and build inputs when
  distributing builds that include this core.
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
  with the recorded Nightshade save-lifetime and NES HD-pack patches in
  `tools/retro-patches`.
  Retain `Copying`, the source copyright headers, the NES NTSC filter's LGPL notice,
  and the bundled libretro-common notices in the matching source/build distribution.
- **[libretro API](https://github.com/libretro/libretro-common)** header, copyright
  2010-2024 The RetroArch team, MIT-style license included in
  `third_party/libretro/libretro.h`. Its exact source is recorded beside it.
- **[rcheevos](https://github.com/RetroAchievements/rcheevos)**, copyright
  2018 RetroAchievements.org, MIT. The optional classic achievement support
  uses the revision and patch pinned in `tools/achievement-dependency.json`.
  Distribute the pinned `rcheevos-inputs/source.tar`, its `LICENSE`, and the
  matching patch and build inputs with a build that uses this library.
- **[PPSSPP](https://github.com/hrydgard/ppsspp)** v1.20.4 by Henrik Rydgård
  and contributors, GPL-2.0-or-later. The optional PSP homebrew adapter pins its
  exact revision, submodules and patches in `tools/retro-cores.json`.
  Preserve `LICENSE.TXT`, the upstream source notices, and each submodule's
  license and notices. Include the matching core and dependency archives,
  patches and build instructions with any distributed build that includes it.
- **[Azahar](https://github.com/azahar-emu/azahar)** and the Citra contributors.
  The Nintendo 3DS development assessment pins its fork, dependencies and patch
  in `tools/retro-azahar-dev.json`. The source closure retains `license.txt`,
  individual source notices, and the pinned dependencies' licenses.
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
