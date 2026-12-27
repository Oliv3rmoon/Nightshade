# Third-party notices

Nightshade (building on ProsperoEden) is licensed under GPL-3.0-or-later (see
[LICENSE](LICENSE)). It builds on the following projects, each under its own
license.

## Launcher, catalog, filters, and diagnostics

Portions copyright the PlayTendoh contributors (`headless/systems/nup_title.h`
and Switch 2 NUP container inspection). Nightshade modified these portions
through 10 December 2026. They are distributed under GPL-3.0-or-later. See
[LICENSE](LICENSE) for the license and warranty terms.

`headless/systems/frontend_media.h` (the `MediaFolder` helper) is imported from
PlayTendoh `port/app/media_folders.h` at `404d32e20a9d418aecf64cfe1038e067ba2bb421`,
modified by Nightshade, and distributed under GPL-3.0-or-later.

## Emulator

- **[EglantinePS5](https://github.com/heydemoura/EglantinePS5)** (`75a552ff`),
  **[Lichii](https://github.com/zortos293/Eglantine)** (in-repo `babdb6bb75` plus
  backported NUP upgrades through `13bd3413` in `0005-lichii-nup-upgrades.patch`),
  **[dav1d](https://code.videolan.org/videolan/dav1d)** (`1.5.1`, BSD-2-Clause), and
  **[eden-nx2](https://git.eden-emu.dev/Takoroka/eden-nx2)** (pinned Switch 2
  adapter lineage), GPL-3.0-or-later.
  Nightshade's Nintendo Switch 2 child runtime (`runtimes/eglantine`) builds from
  the pinned commit, in-repo `Lichii` Switch 2 sources, and patches
  recorded in `tools/runtimes.json` and `tools/runtime-patches/eglantine/`.
  Corresponding Source includes the pinned commit, patches (`0001`–`0042`, no `0037`), overlays
  (`nightshade_child.h`, `src/ps5_libc_shims.c`), and build recipe.
  Patches `0021`–`0040` port or follow work offered to EglantinePS5, GPL-3.0-or-later:
  [pull request 113](https://github.com/heydemoura/EglantinePS5/pull/113) and its follow-up commit
  `88afccb` by TheSkelly, with reports by vince123123l,
  [pull request 110](https://github.com/heydemoura/EglantinePS5/pull/110) by swizard, and ten
  commits of [pull request 137](https://github.com/heydemoura/EglantinePS5/pull/137) by Extremys. Each
  patch names its commit and what was changed here. Patch `0038` follows Mihawk's
  PS5_Lichii `a2c1edb`, GPL-3.0-or-later. Patch
  `0031` also carries a change of the console's Vulkan driver, Mihawk's PS5_Mesa `f5610fe270` (MIT,
  copyright 2026 Mihawk). Patch `0042` follows
  [pull request 2591](https://github.com/zortos293/Lichii/pull/2591) of Lichii by Zortos,
  GPL-3.0-or-later. Patch `0041` is written for Nightshade; its idea, restart points for a large
  packed file, is from [PS5_Mariachii](https://github.com/mihawk-99/PS5_Mariachii), GPL-3.0-only, and
  no code is taken from it.
- **[ares](https://github.com/ares-emulator/ares)**, ISC license. Nightshade's
  iQue Player interpreter adapter (`libares_ique.a`) builds from the pinned ares
  revision in `tools/build-ares-sdk.py`, together with bundled
  **[sljit](https://github.com/zherczeg/sljit)** (BSD-2-Clause) and
  **[libchdr](https://github.com/rtissera/libchdr)** (BSD-3-Clause). Preserve the
  ares ISC notice, `sljit` and `libchdr` notices, and bundled source/build inputs.
- **[Porpoise-X](https://github.com/premohq/Porpoise-X)** (`63f4d47e`) and
  **[Dolphin](https://github.com/dolphin-emu/dolphin)**, GPL-2.0-or-later.
  Nightshade's GameCube and Wii child runtime (`runtimes/dolphin`, packaged as
  `Nightshade-Pack-dolphin.zip`, including `cores/dolphin_libretro.so`) builds
  from the pinned commit and patches
  `tools/runtime-patches/dolphin/0001-nightshade-child-handoff.patch` and
  `tools/runtime-patches/dolphin/0002-nightshade-dolphin-rebrand.patch`. Preserve
  `LEGAL.txt` and Dolphin/Porpoise-X copyright and GPL-2.0-or-later notices, and
  include Corresponding Source when distributing binaries.
- **[PCSX2](https://github.com/PCSX2/pcsx2)** and
  **[Crux2 by Press5elect](https://github.com/Press5elect/Crux2)** (`61d1507f`),
  GPL-3.0-or-later. Nightshade's PlayStation 2 child runtime (`runtimes/pcsx2`)
  builds from the pinned commit and
  `tools/runtime-patches/pcsx2/0001-nightshade-child-handoff.patch`. Per GPL-3.0
  §7(b), preserve all Press5elect Crux2 attribution notices (`LEGAL.txt`,
  `NOTICE.txt`, `licenses/`, and the About screen attribution) and include
  Corresponding Source when distributing binaries.
- **[Play!](https://github.com/jpd002/Play-)** (`1f272327`), BSD-2-Clause. Used
  for host PlayStation 2 diagnostic verification (`tools/check-retro-session.py`
  `--core-id play` / `tools/retro-cores.json`); not packaged on PS5.
- **[Cemu](https://github.com/cemu-project/Cemu)** (`cc6fea125a`), MPL-2.0.
  Nightshade's optional Wii U child runtime (`runtimes/cemu`, packaged as
  `Nightshade-Pack-cemu.zip`, `enabled: true`, `"included_in_default_package": false`)
  and standalone PowerPC/Vulkan diagnostics (`tools/wiiu-diagnostic`) build from
  the pinned Cemu revision (`cc6fea125a5d4f559c662d13c5f4af0b6dd0876f`) with
  Nightshade's patches (`tools/runtime-patches/cemu/`), GPL-3.0-or-later PS5 port
  glue, and Belladonna RADV / `PS5_MihawkGen` integration. The PS5 port includes
  work by the PlayTendoh contributors
  ([PlayTendoh](https://github.com/premohq/PlayTendoh) `2bdaa84b`), GPL-3.0-or-later.
  Explicit dependency
  notices for `runtimes/cemu`: **[ZArchive](https://github.com/Exzap/ZArchive)**
  (MIT), **Boost 1.90.0** (Boost Software License 1.0), **pugixml 1.15** (MIT),
  **libzip 1.11.4** (BSD-3-Clause), **glslang 15.1.0** (BSD-3-Clause /
  Apache-2.0 / MIT), **RapidJSON** (MIT), **glm** (Happy Bunny / MIT),
  **Dear ImGui** (MIT), and **LLVM compiler-rt 18.1.8** (`emutls.c` / `x86.c`,
  Apache-2.0 WITH LLVM-exception). Preserve `LEGAL.txt`, Cemu's `LICENSE.txt`,
  file notices, and matching Corresponding Source / build inputs when distributing
  `Nightshade-Pack-cemu.zip` or diagnostic binaries.
- **[RPCS3](https://github.com/RPCS3/rpcs3)**, GPL-2.0-only. Used strictly for
  standalone host PPU/PS3 diagnostic tooling (`tools/check-ps3-homebrew.py` and
  `tools/ps3-diagnostic`); never linked into Nightshade PS5 ELF targets
  (`runtimes/rpcs3` remains `enabled: false`).
- **[Vita3K-libretro](https://github.com/WizzardSK/vita3k-libretro)**, based on
  Vita3K, GPL-2.0-or-later. The experimental host CPU adapter uses the pinned
  libretro source and its recursive dependencies. It uses a modified
  **[touchhle-arm-interpreter](https://github.com/moleworld-dev/touchhle-arm-interpreter)**,
  MPL-2.0, **[FFmpeg](https://ffmpeg.org)** n7.1.2 (LGPL-2.1-or-later / GPL-2.0-or-later
  per build configuration in `tools/vita-interpreter-probe/sdk/build-native-ffmpeg.sh`),
  and **[cubeb](https://github.com/mozilla/cubeb)** (ISC license, patched by
  `tools/vita-interpreter-probe/vita3k/cubeb-ps5.patch`). The revisions and patches
  are recorded in `tools/vita-interpreter-probe`. Preserve the Vita3K `COPYING.txt`
  file and bundled notices, the interpreter `LICENSE` file and file notices, FFmpeg
  notices (`COPYING.LGPLv2.1` / `COPYING.GPLv2`), and cubeb's `LICENSE` (ISC).
  Include the matching source, patches and build inputs when distributing a
  binary that includes the adapter, interpreter, FFmpeg, or cubeb.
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
  The experimental Nintendo 3DS adapter pins its fork, dependencies and patch
  in `tools/retro-azahar-dev.json`. GPL-2.0-or-later, with parts under
  GPL-3.0-or-later and with two exceptions: the part of `vfp_helper.h` derived from
  the Linux kernel (Copyright 2004 ARM Limited) is GPL-2.0-only, and the notice of
  `debug_utils.h` says "GPLv2" and names no later version. See
  `tools/retro-patches/README.md`. The source closure retains `license.txt` (GPLv2), carries the
  GPLv3 text as `.nightshade-headers/LICENSE`, and keeps the individual source
  notices and the pinned dependencies' licenses.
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
  Fixes Eden made after that commit are adapted to the pinned source where the build rewrites it
  (`tools/prepare-vulkan-port.py`, which names the pull request at each place), by their authors
  as Eden's history gives them: the guest's wait for an idle GPU as a memory barrier (#4859; the
  problem first pointed out in Citron-NEO, by borb), an instanced vertex array draw that is drawn
  once (#4862) and a shown buffer returned at the refresh that ends its time (#4548), by John; transform feedback ending with the counters it
  began with (#4499), by John with Pavel Barabanov; a copy between images whose texels differ in
  size (#4546), by John, crediting Amicuchu; the present thread no longer flushing the renderer's
  scheduler (#4839) and a texture deleted while it is converted (#4807), by brickframe; counter reports left over at the end of a command list
  (#4759), by kadenm; and occlusion query results published in order (#4736), by xbzk.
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

- **[Belladonna](https://github.com/Oliv3rmoon/Belladonna)** (`de53dfb2a0cb7ee8a4f9a287b2fd039a1e0c5cdf`, 2.0.3) by
  Oliv3rmoon. Nightshade's fork of Mihawk's PS5 Mesa (RADV, mainly MIT) and its
  PS5 platform layer (GPL-3.0-or-later). Pinned in `tools/deps.json` and carried as
  `tools/driver-sources/belladonna-2.0.3-de53dfb.bundle` on top of public commit
  `bd34ec1aff7e26f88010bb359b1fcec46577e9fd`. A build's own source archive
  (`Nightshade-v<version>-source.tar.gz`, offered with the build) holds that bundle and the
  driver's tree as `inputs/git/belladonna.tar`. Some of its workarounds for the PS5's graphics
  chip are from Mihawk's PS5_Mesa commit `0a89f373` (MIT).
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
- **[ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus)** by drakmor,
  GPL-3.0-or-later. Upstream PS5 sandbox mounting & homebrew mount daemon
  ecosystem (supporting `/user/app/<title ID>/mount.lnk` discovery and serving as
  the upstream GPL-3.0 base forked by NightMount 2.0). Preserve upstream
  copyright and GPL-3.0-or-later notices when distributing derived binaries.
- **[PS5-Lapy-JB-Daemon](https://github.com/ArkSama/PS5-Lapy-JB-Daemon)** by
  ArkSama, with the cooperative owned-root design from
  **[mpereiraesaa's fork](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon)** (`57fcc19b7f57e46c823d6f2a6c6233ebf3288079`).
  Lapy is MIT licensed; its shared protocol header is LGPL-2.1-or-later.
  Nightshade pins `57fcc19b7f57e46c823d6f2a6c6233ebf3288079`, invokes its unmodified exact-title helper build,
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
  1.1 (`third_party/fonts`). The launcher's font is baked from Montserrat Medium,
  and the Wii U player's in-game menu uses it.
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
- **[PlayDen](https://github.com/leolobato/playden-ps5)** (`leolobato/playden-ps5`),
  GPL-3.0-or-later (`FAKE77031` external companion app and read-only
  `FAKE78001`–`FAKE78999` Windows game tile bridge). Nightshade does not bundle
  PlayDen, `playden-kit`, or Windows/Wine binaries inside `PPSA99008`; users
  optionally install PlayDen directly from upstream releases (`playden-update.json`
  and `SHA256SUMS`), and Nightshade discovers and launches installed
  `FAKE77031` / `FAKE78xxx` tiles via `app-launch.elf`. Preserve all upstream
  PlayDen copyright and GPL-3.0-or-later license notices.
- **[prospero-win](https://github.com/mpereiraesaa/prospero-win)**
  (`mpereiraesaa/prospero-win`), GPL-3.0-or-later. Upstream Windows-on-PS5
  compatibility layer used externally by PlayDen (`FAKE77031`); never bundled
  or redistributed inside Nightshade (`PPSA99008`). Preserve all upstream
  `prospero-win` copyright and GPL-3.0-or-later license notices.
- **[VI-Patch](https://github.com/ZiZc3/VI-Patch)** (`ZiZc3/VI-Patch`, optional
  `PPSA38500` patch companion, all rights reserved / no open-source license).
  **NOT bundled, vendored, or redistributed** in Nightshade (`PPSA99008`) or its
  release packages; available solely as an opt-in user-initiated direct
  download from upstream GitHub Releases and local `/data/vi-patch/vipatch.txt`
  configuration editor.

## Thanks

ProsperoEden exists thanks to the Eden maintainers and contributors, Mihawk,
mpereiraesaa, John Törnblom, SvenGDK, and the whole PS5 homebrew community.

## Lua 5.4.9

Embedded launcher scripting runtime. Copyright Lua.org, PUC-Rio. MIT license; see `third_party/lua/LICENSE.txt`. Source and checksum: `third_party/lua/SOURCE.json`.
