<p align="center">
  <img src="docs/images/quicksilver-banner.jpg" width="100%" alt="Project Quicksilver — Nightshade 2 × Belladonna 2.0: 34 systems. One library. Powered by Belladonna 2.0.">
</p>

<p align="center">
  <img src="docs/images/quicksilver-wordmark.png" width="100%" alt="Project Quicksilver — Nightshade 2 × Belladonna 2.0 — 34 Systems · One Unified PS5 Library · Open Source">
</p>

<p align="center">
  <a href="https://github.com/Oliv3rmoon/Nightshade/releases"><img src="https://img.shields.io/github/v/release/Oliv3rmoon/Nightshade?include_prereleases&style=for-the-badge&color=e82252&labelColor=12131b&label=PUBLIC%20BUILD" alt="Newest public build"></a>
  <a href="https://discord.gg/pSqgRU3YP9"><img src="https://img.shields.io/badge/NIGHTLY-DISCORD-924eff?style=for-the-badge&logo=discord&logoColor=white&labelColor=12131b" alt="Discord: join nightly"></a>
  <a href="https://nightly-insider.nightly-ps5.workers.dev"><img src="https://img.shields.io/badge/NIGHTLY-INSIDER-e82252?style=for-the-badge&labelColor=12131b" alt="nightly insider"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/LICENSE-GPL--3.0-6b7280?style=for-the-badge&labelColor=12131b" alt="License: GPL-3.0-or-later"></a>
  <a href="https://buymeacoffee.com/oliv3rmoon"><img src="https://img.shields.io/badge/SUPPORT-BUY%20A%20COFFEE-e82252?style=for-the-badge&logo=buymeacoffee&logoColor=white&labelColor=12131b" alt="Buy me a coffee"></a>
</p>

<p align="center">
  <img src="docs/images/quicksilver-pillars.png" width="100%" alt="34 Unified Systems · 120 Hz Belladonna 2.0 · Under 400 MB Modular PS5 Package · 30 Complete Locales">
</p>

> [!IMPORTANT]
> **Project Quicksilver (`Nightshade 2 × Belladonna 2.0`) is coming soon.** Final graphics, UI elevation, and verification are wrapping up right now before the public drop. **Switch runs on PS5 hardware today**; all additional roadmap systems are wired in development or planned until verified on a physical PS5 console. Existing public builds and matching source stay live on [Releases](https://github.com/Oliv3rmoon/Nightshade/releases) and [nightly insider](https://nightly-insider.nightly-ps5.workers.dev).

<p align="center">
  <sub>If Nightshade helps you, a ⭐ on GitHub helps other PS5 homebrew owners find it.</sub>
</p>

<br>

<p align="center">
  <img src="docs/images/quicksilver-sec-01.png" width="100%" alt="01 — The Unified Platform · Project Quicksilver · Nightshade 2">
</p>

<p align="center">
  <img src="docs/images/quicksilver-hero.jpg" width="100%" alt="Project Quicksilver — Nightshade 2 Flagship Launch Hero: 34 systems, one unified PS5 library">
</p>

**Nightshade 2** brings the full multi-system PS5 emulation roadmap under one obsidian roof — uniting Nintendo, Sony, Sega, and handheld eras in a single modular open-source launcher built by **[Oliv3rmoon](https://github.com/Oliv3rmoon)**.

- **One library, zero launcher hopping:** Switch runs on PS5 today, backed by isolated modular child runtimes (`eglantine`, `retro`, `vita3k`, `porpoise`, `pcsx2`/`Crux2`) so heavy cores stay decoupled from the lean main `eboot.bin`.
- **Engineered around real PS5 hardware ceilings:** Modular packaging targets `< 400 MiB` default `PPSA99008` image size, tuned with `128 MiB` CPU page tables (`cpuPageTableSize`) and `320 MiB` flexible memory (`flexibleMemorySize`) in `sce_sys/param.json`.
- **Clean open-source discipline:** Complete matching Corresponding Source delivered with every release; zero bundled proprietary DLLs, Sony SDK modules, encryption keys, or BIOS files.

<br>

<p align="center">
  <img src="docs/images/quicksilver-sec-02.png" width="100%" alt="02 — Belladonna 2.0 Engine · Vulkan RADV · 60↔120 Hz · BFI · Recovery">
</p>

<p align="center">
  <img src="docs/images/quicksilver-belladonna.jpg" width="100%" alt="Belladonna 2.0 for Nightshade 2: Vulkan 1.4 RADV, Hybrid Clean-HUD FG, BFI 0-100%, 60↔120 Hz Auto, Persistent Shader Cache, Adaptive Recovery">
</p>

**[Belladonna 2.0](https://github.com/Oliv3rmoon/Belladonna)** is Nightshade 2's dedicated PS5 Vulkan/RADV graphics and pacing engine — forked from Mihawk's PS5 Mesa/RADV port and rebuilt around closed-loop console telemetry and stability:

| Capability | Design |
| --- | --- |
| **Dynamic `60 ↔ 120 Hz` Auto-Switch** | Keeps the launcher quiet at `60 Hz` by default, engages `120 Hz` cleanly in-game when enabled, and automatically restores `60 Hz` on exit. |
| **Clarity & Frame Pacing** | `0–100%` Black Frame Insertion (BFI), **Hybrid Clean-HUD** frame generation (preserving menus, overlays, and second screens), **Character Guard** anti-ghosting, subtle & curved CRT shaders, and live sharpening/color controls. |
| **Persistent Shader Cache & Watchdog** | Bounded shader-cache flush on game exit (preventing premature teardown cutoffs), GPU stall watchdog with soft recovery, rotated previous-run crash logs (`*-prev.txt`), capped `boot.log`, and automatic **Safe Launch** fallback. |
| **Presets Made for Real TVs** | Built-in `120 Hz Boost`, `Balanced`, `Ultra Graphics`, and `Safe` presets with per-game overrides and instant show/hide performance HUD. |

<br>

<p align="center">
  <img src="docs/images/quicksilver-sec-03.png" width="100%" alt="03 — Living Room Interface · 30 Locales · Collections · Setup Doctor">
</p>

<p align="center">
  <img src="docs/images/quicksilver-ui.jpg" width="100%" alt="Nightshade 2 elevated software UI showcase anchored by the sculpted Liquid Mercury 2 mark">
</p>

- **Fast at any library size:** Custom **Collections**, single-pass directory artwork scanning, fast `L2`/`R2` and `A–Z` jump navigation, and `.zip`/`.7z` retro archive scanning.
- **Zero-guesswork setup:** **Setup Doctor** points directly to any missing user-dumped key, firmware, or BIOS file, keeps non-truncating key/config I/O, supports standalone `/data/prosperoeden` save data non-destructively, and integrates **RomM** save sync.
- **Built for DualSense:** Unified glass in-game sheet with a **live DualSense controller tester & remapper**, per-game controller profiles, Rest Mode pause handling, and toggleable **auto-pause on PS5 `Create`**.
- **30 complete languages:** Full launcher localization across 30 `.po` catalogs with RTL and accessibility support.

<br>

<p align="center">
  <img src="docs/images/quicksilver-sec-04.png" width="100%" alt="04 — 34-System Roadmap · Honest Console Verification Status">
</p>

<p align="center">
  <img src="docs/images/quicksilver-roadmap-bar.png" width="100%" alt="Honest PS5 Hardware Verification Breakdown: 1 Console Verified (Switch), 31 In Development, 2 Planned (Wii U and PS3)">
</p>

> Every system in Nightshade 2 displays its real hardware status honestly in-app. Only **Switch** is verified on physical PS5 hardware today; all other systems remain labeled **In Development** or **Planned** until tested and verified on console.

| Status | Systems | Notes |
| --- | --- | --- |
| **Runs on PS5 today** | **Switch** | Primary verified PS5 target (`PPSA99008`); bring your own legally dumped keys, firmware, and games. |
| **In development (wired in builds)** | **Switch 2**, **GameCube**, **Wii**, **PS2**, **3DS**, **DS**, **Nintendo 64**, **iQue Player**, **PS1**, **PSP**, **PS Vita**, **NES**, **Famicom Disk System**, **VS. System**, **SNES**, **Satellaview**, **Game Boy**, **Game Boy Color**, **Game Boy Advance**, **Super Game Boy**, **Virtual Boy**, **Pokémon mini**, **Game & Watch**, **Master System**, **Mega Drive / Genesis**, **Sega CD**, **32X**, **Game Gear**, **Sega Saturn**, **Dreamcast**, **PC Engine / TurboGrafx-16**, **Neo Geo Pocket** | Wired across main `eboot.bin` and isolated modular child runtimes (`eglantine`, `retro`, `vita3k`, `porpoise`, `pcsx2`/`Crux2`); not yet verified on physical PS5 hardware. |
| **Planned (host diagnostics & research)** | **Wii U**, **PS3** | Host-verified diagnostics and catalog wiring only; PS5 child blockers and GPL boundaries documented transparently in-repo. |

<details>
<summary><strong>Preview Project Quicksilver Pre-Launch Teaser &amp; PS5 Home Tile</strong></summary>

<br>

<p align="center">
  <img src="docs/images/quicksilver-teaser.jpg" width="100%" alt="Project Quicksilver — Nightshade 2 × Belladonna 2.0 Coming Soon">
</p>

<p align="center">
  <img src="docs/images/quicksilver-icon0.png" width="180" alt="Nightshade 2 Project Quicksilver PS5 Home Screen Icon">
</p>

</details>

<br>

<a name="apps"></a>

<p align="center">
  <img src="docs/images/quicksilver-sec-05.png" width="100%" alt="05 — The Nightshade Family · Open-Source PS5 Homebrew Ecosystem">
</p>

Nightshade comes with companion open-source apps of its own, each with its own repository and releases:

| App | What it is | Title ID |
|---|---|---|
| [**Physalis**](https://github.com/Oliv3rmoon/Physalis) *(was Nightshade TV)* | Live TV, movies and series from your own IPTV playlists, Xtream accounts, and Plex. | `PPSA99003` |
| [**Datura**](https://github.com/Oliv3rmoon/Datura) *(was Nightshade Stream)* | Moonlight game streaming: play your PC's games on the PS5, up to 4K and 120 FPS. | `PPSA99002` |
| [**Mandrake**](https://github.com/Oliv3rmoon/Mandrake) *(was Nightshade Station)* | PS1 emulation on SwanStation, with a cover-flow shelf, up to 16x resolution and save states. | `PPSA98510` |
| [**Dulcamara**](https://github.com/Oliv3rmoon/Dulcamara) *(was Nightshade Player)* | RPG Maker 2000 and 2003 games on EasyRPG, on Mandrake's frontend. Ren'Py visual novels are in its 0.2.0 test release. | `PPSA99010` |
| [**Solanum**](https://github.com/Oliv3rmoon/Solanum) ([website](https://oliv3rmoon.github.io/Solanum-Catalog/)) | Open-source PS5 homebrew store installing, updating, rolling back, and uninstalling apps verified against SHA-256 digests pinned in the open [catalog](https://oliv3rmoon.github.io/Solanum-Catalog). | `PPSA76526` |
| [**Belladonna 2.0**](https://github.com/Oliv3rmoon/Belladonna) | Nightshade 2's PS5 Vulkan/RADV driver and pacing stack: Mesa RADV through Mihawk's PS5 port, plus closed-loop telemetry, stall recovery, `60 ↔ 120 Hz` switching, BFI, and shader-cache management. | driver library |

**Settings > Apps** gets, updates and opens Physalis, Datura and Mandrake, and Solanum installs the rest; see [Nightshade's apps](docs/INSTALL.md#nightshades-apps). Physalis is based on [ProsperoTV](https://github.com/ThatGuyKalvin/ProsperoTV), Datura on [ProsperoLight](https://github.com/LedyBacer/ProsperoLight) and Mandrake on darkxex's [SwanStationPS5](https://github.com/darkxex/SwanStationPS5); Dulcamara and Solanum are built on Mandrake's frontend.

---

## Install

> [!TIP]
> **Target hardware baseline:** PS5 system software **≤ 13.60** with **Kstuff-NG 1.00 / kstuff-lite** and **[ShadowMountPlus 1.7beta4](https://github.com/drakmor/ShadowMountPlus/releases/tag/1.7beta4) or newer** (`kstuff` is not currently functional on 14.00+ hardware). ShadowMountPlus mounts Nightshade, `/data`, USB, and extended storage directly into the app sandbox. With older setups, Nightshade falls back to its bundled [Lapy](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon) helper over TCP port 9021.

1. Download the release ZIP from [Releases](https://github.com/Oliv3rmoon/Nightshade/releases) (or [nightly insider](https://nightly-insider.nightly-ps5.workers.dev)) and unzip it. Close Nightshade first if updating by hand.
2. Copy `PPSA99008` to `/data/homebrew/PPSA99008` on the PS5 (or any folder ShadowMountPlus scans, such as `/mnt/usb0/homebrew/PPSA99008`).
3. Ensure your ELF loader is listening on TCP port 9021 for menu updates and fallback elevation.
4. Place your own legally dumped keys, firmware, BIOS (where needed), and games in your **game files folder** ([layout guide](docs/INSTALL.md#game-files-folder)) on internal, M.2, external, or USB storage.
5. Open **Nightshade**, go to **Settings > Game files**, pick your folder (default `/data/prosperoeden` for non-destructive compatibility with existing saves), then reopen Nightshade and open **Library**.

---

## Guides and docs

<a name="game-files-folder"></a><a name="app-data"></a><a name="updating"></a><a name="going-back-to-the-previous-version"></a><a name="moving-save-data"></a><a name="mods"></a><a name="quick-start-with-romm"></a><a name="download-sources"></a><a name="romm"></a><a name="save-sync"></a><a name="romm-1"></a><a name="performance-settings"></a><a name="frame-generation"></a><a name="post-processing"></a><a name="profiles"></a><a name="settings-per-game"></a><a name="button-mapping"></a><a name="language-and-accessibility"></a><a name="upgrading-from-an-earlier-alpha"></a><a name="roadmap"></a>

| Guide | What is in it |
|---|---|
| [Game files, app data and updates](docs/INSTALL.md) | Folder layout, settings/saves/logs paths, USB backup & restore, updating and rollback, Nightshade's family apps |
| [Settings](docs/SETTINGS.md) | Performance presets, Belladonna 2.0 options, BFI/CRT/frame generation, per-game profiles, controller mapping, 30 languages & accessibility |
| [Save data](docs/SAVES.md) | Moving save data in and out, standalone `/data/prosperoeden` compatibility, and save sync |
| [Download sources and RomM](docs/DOWNLOADS.md) | Connecting a RomM server or local source and managing the download queue |
| [Themes](docs/THEMES.md) | Launcher theme architecture |
| [Wallpapers](docs/WALLPAPERS.md) | Custom backgrounds, folder paths, and supported image formats |
| [Building](docs/BUILDING.md) | Building from source and verifying release packages |
| [Changelog](docs/CHANGELOG.md) | Release-by-release change history |
| [Roadmap](docs/ROADMAP.md) | Full 34-system roadmap and verification status |

### In-game shortcuts

| Shortcut | Action |
|---|---|
| Touchpad + R1 | Show / hide the performance HUD |
| Touchpad + L1 | Open in-game sheet / end game cleanly and flush shader cache |

---

## Support and reports

<a name="issues-and-reports"></a>

- **Feature or game requests:** [open a request](https://github.com/Oliv3rmoon/Nightshade/issues/new/choose) or ask in **[nightly on Discord](https://discord.gg/pSqgRU3YP9)** (`#requests`).
- **Bug reports:** Open an issue with the game/title ID, Nightshade version, PS5 model & firmware (`≤ 13.60`), jailbreak/ShadowMountPlus version, settings used, and your exported diagnostics log ZIP.
- **Support development:** [buy me a coffee](https://buymeacoffee.com/oliv3rmoon).

**No piracy.** Nightshade is strictly for games, keys, firmware, and BIOS you legally own and dumped yourself. Requests or links to copyrighted files are removed.

---

## Built on

Nightshade is an unofficial open-source project built on **ProsperoEden** by BlackBearReloaded and its contributors, the PS5 port of the **Eden** emulator, alongside the open-source emulator cores behind each roadmap system. Neither upstream project endorses Nightshade. Many thanks to everyone whose work makes this possible:

- **[Eden](https://github.com/eden-emulator/mirror)** and its contributors, plus Takoroka's [eden-nx2](https://git.eden-emu.dev/Takoroka/eden-nx2) and the open-source Switch 2 runtime ecosystem.
- **Mihawk**, for [PS5 Mesa](https://github.com/mihawk-99/PS5_Mesa), [PS5 Vulkan](https://github.com/mihawk-99/PS5_Vulkan) (which Belladonna forks), [PS5 MihawkGen](https://github.com/mihawk-99/PS5_MihawkGen), and the Game Forwarder of [PS5 RetroArch](https://github.com/mihawk-99/PS5_RetroArch).
- **BlackBearReloaded**, for the PS5 Native App Boilerplate and `ps5-opengl`.
- **Press5elect**, for **Crux2** (`pcsx2-ps5`) PS2 child runtime architecture and attribution.
- **[ps5-vulkan](https://github.com/mpereiraesaa/ps5-vulkan)** by mpereiraesaa, **[ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus)** by drakmor, **[nsz](https://github.com/nicoboss/nsz)** by nicoboss, **[RomM](https://github.com/rommapp/romm)**, and the open-source **libretro**, **ares**, **Azahar**, **Vita3K**, and **Porpoise / Dolphin** communities (full licenses in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).
- **ProsperoTV, ProsperoLight and SwanStationPS5**, which Physalis, Datura and Mandrake are based on (see [the family](#the-nightshade-family)).

<details>
<summary>Elevation credits</summary>

Filesystem elevation uses [PS5-Lapy-JB-Daemon](https://github.com/ArkSama/PS5-Lapy-JB-Daemon), created by ArkSama. Nightshade follows the cooperative owned-root design and implementation of the Lapy fork made for ProsperoEden by BlackBearReloaded, which is based on [mpereiraesaa's cooperative helper](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon). The build pins that source, builds its exact-title one-shot helper without local payload changes, verifies the upstream-generated manifest, and includes the resulting ELF in the release. The donor-release and firmware 13.60 fixes pinned here were merged upstream in [PS5-Lapy-JB-Daemon PR #48](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon/pull/48) and [PR #49](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon/pull/49). The pinned `57fcc19` helper also includes the guarded target-lifetime and fail-closed accounting changes from [PR #50](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon/pull/50). The previous `54a095c` helper passed five automated launch/elevate/close cycles on firmware 6.02 and five on 12.70 with root access and balanced donor references. The pinned helper completed the target-exit stress and a full one-shot elevation on firmware 12.70; it still requires an attended qualification run on firmware 6.02.

</details>

## Thanks

Thanks to the testers in the nightly Discord who try every test build and send logs.

Thank you to the people who test on their own consoles and report what they find, here and in the project Nightshade is built on:

- **uzzielchaidez, pankosoknap, pnvnd, yokozuna47 and RuiNelson**, who ran Nightshade's first builds.
- **Jones** ([X](https://x.com/Jonesskulls), [GitHub](https://github.com/AgentJonesy)), for helping with testing.
- **Phronesis**, for helping with testing.
- **szampan** ([GitHub](https://github.com/heni0xyz)), for helping with testing.
- **BunkinBacon**, for helping with testing.
- **Cold** ([GitHub](https://github.com/JMUtechnologies)), for testing and for submitting a prototype of per-game presets and in-app compatibility reports (ProsperoEden pull request #127, not merged).

Thank you also to the code, documentation and translation contributors (several also help with testing):

- **Mihawk** ([GitHub](https://github.com/mihawk-99)), besides the driver the Vulkan renderer runs on and the MihawkGen frame generation: cheats that can be chosen one by one, the fix for the crash when a game with cheats stops, the driver's shader cache working on the console, a fix for games that come without control data, and the driver build reading its versions from one place.
- **quatrixone** ([GitHub](https://github.com/quatrixone)), for the Performance settings and their seven switches, also per game, and for a much faster first compilation of a game's code.
- **Martin Pham** ([GitHub](https://github.com/MartinPham)), for starting a game straight from its path, which is what forwarders on the home screen use.
- **matschi95** ([GitHub](https://github.com/matschi95)), for the RomM integration (browsing, downloading and playing games from your own server, and save sync) and for finding and fixing the stutter that log writes caused every few seconds.
- **v0ltfault** ([GitHub](https://github.com/v0ltfault)), for tracking down why every game ended at its first picture on system software 7.40, with a fix and a write-up of the findings.
- **gyn7561** ([GitHub](https://github.com/gyn7561)), for bringing frame generation to the PS5, with its settings, and for the log lines that say why it is or is not running.
- **Bauls Deep** ([GitHub](https://github.com/bawsdeep)), for testing, the Slate theme and accent presets and their polish, wallpapers of your own, menu button remapping, the Vulkan submission fix, the Nix shell that sets up the whole build environment with one command, for the texture collector's lookahead, where the fix for the half-second freezes began, for the development timers and the recorded-input replay, for the FPS overlay as a system monitor, and for bringing MihawkGen frame generation into the app.
- **lunar-me** ([GitHub](https://github.com/lunar-me)), for a correction to the README.
- **OverkillLabs** ([GitHub](https://github.com/OverkillLabs3)), for testing, the fix that keeps the fast path for exclusive memory accesses with Faster CPU emulation on, and for PS5 Pro memory mode.
- **EIREXE** ([GitHub](https://github.com/EIREXE)), for the RNG seed per game, which lets mods that tell an emulator from a console by where the game is loaded work.
- **rpromas** ([GitHub](https://github.com/rpromas)), for finding and fixing the crash in games that open the microphone.
- **mzet97** ([GitHub](https://github.com/mzet97)), for finding and fixing why the texture collector stopped freeing graphics memory, which let it fill up at resolutions above 1x.
- **Guilherme Amado** ([GitHub](https://github.com/GuilhermeAmado)), for HD rumble through DualSense audio haptics, with motor fallback.
- **Tiang-88** ([GitHub](https://github.com/Tiang-88)), for per-game console memory layouts and showing the game's own resolution in the performance overlay.
- **kasobos67** ([GitHub](https://github.com/kasobos67)), for custom launcher support, and launcher pack updates from a feed with a faster library for packs.
- **Rockiu0** ([GitHub](https://github.com/Rockiu0)), for JIT and memory-access optimizations, GPU command and texture-cache improvements, Vulkan rendering fixes, CPU scheduling and vsync changes, OpenGL queue tuning, build tooling, and OnionHEN elevation support.
- **cippy-9** ([GitHub](https://github.com/cippy-9)), for the Malay (ms-MY) translation.
- **bf39l** ([GitHub](https://github.com/bf39l)), for the GPU buffer cache, NVDRV/SMMU, Vulkan shader/cache, and guest-fault stability patches in [bf39l/ProsperoEden](https://github.com/bf39l/ProsperoEden) adapted into Nightshade 1.5.
- **bluegaterune, renhexforge, GameNostalgic0 and bobrass**, for testing, logs, and bug reports that shaped Nightshade 1.5.
- **Oliv3rmoon** ([GitHub](https://github.com/Oliv3rmoon)), for letting games with many pipelines start, keeping the driver's pipeline cache when a write is cut short, naming the refused allocation in crash reports, and reading a packed update's languages for a game's language.

<!-- bbr-footer:start -->
<!-- Generated by ps5-homebrew-dev-protocol/scripts/readme-footer. Edit the template there, not here. -->

## Credits

Built with the [PS5 Payload SDK](https://github.com/ps5-payload-dev/sdk) by John Törnblom (ps5-payload-dev).
Third-party components, authors and licenses are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## License

Copyright © 2026 BlackBearReloaded. Licensed under GPL-3.0-or-later; see [LICENSE](LICENSE). Third-party components keep their own licenses. Public binaries correspond to the tagged source in this repository and are accompanied by their matching complete Corresponding Source. Insider binaries are delivered with their matching complete Corresponding Source, build instructions and license notices.

## Disclaimer

- **No affiliation.** This is an independent homebrew project. It is not
  affiliated with, endorsed by, or sponsored by Sony Interactive Entertainment.
  "PlayStation", "PS5" and related marks are trademarks of Sony Interactive
  Entertainment Inc. This project is not affiliated with or endorsed by the Eden project.
- **No proprietary material.** No Sony SDK, firmware, encryption keys or
  decrypted system modules are included.
- **No warranty.** This project is provided "as is", without warranty of any
  kind, to the extent permitted by law. See sections 15 and 16 of the GPL.
- **Use at your own risk.** Running homebrew requires a modified console, which
  may void its warranty, breach the platform's terms of service, or cause data
  loss.
- **Legal use only.** Use it only with hardware, accounts and content you own.
  This project does not support or enable piracy.
<!-- bbr-footer:end -->

## Help Nightshade grow

- **Star the repo.** It is the quickest way for other PS5 owners to find Nightshade. ⭐
- **Join [nightly on Discord](https://discord.gg/pSqgRU3YP9)** to ask questions, follow test builds and request fixes.
- **Share clips** and screenshots of games running on Nightshade, with the game and the version you played.
- **Send logs** when something goes wrong. That is how the Tears of the Kingdom fixes were found.
