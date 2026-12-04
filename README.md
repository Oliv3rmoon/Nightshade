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
  <img src="docs/images/quicksilver-pillars.png" width="100%" alt="34 Unified Systems · 120 Hz Belladonna 2.0 · Under 400 MiB Modular PS5 Package · 30 Complete Locales">
</p>

> [!IMPORTANT]
> **Project Quicksilver (`Nightshade 2 × Belladonna 2.0 × NightMount 2.0`) is coming soon.** Final UI elevation, multiplayer, DualSense hardware features, and verification are wrapping up right now before the Insider & public drop. **Switch runs on PS5 hardware today**; all additional roadmap systems, online multiplayer modes, DualSense trigger features, and companion bridges are wired in development or planned until verified on a physical PS5 console. Existing public builds and matching source stay live on [Releases](https://github.com/Oliv3rmoon/Nightshade/releases) and [nightly insider](https://nightly-insider.nightly-ps5.workers.dev).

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

**Nightshade 2** brings the full multi-system PS5 emulation roadmap under one obsidian roof — uniting Nintendo, Sony, Sega, handheld, and companion Windows PC libraries in a single modular open-source launcher built by **[Oliv3rmoon](https://github.com/Oliv3rmoon)**.

- **One library, zero launcher hopping:** Switch runs on PS5 today, backed by five isolated modular child runtimes (`eglantine`, `retro`, `vita3k`, `dolphin` — **Nightshade Dolphin**, and `pcsx2`/`Crux2`) so heavy cores stay decoupled from the lean main `eboot.bin`.
- **PlayDen Windows PC Bridge & Opt-In Companions:** Native read-only discovery and direct launch for installed **[PlayDen](https://github.com/leolobato/playden-ps5)** (`FAKE77031` / `FAKE78001`–`FAKE78999`) Windows PC game tiles right alongside your console library, plus an optional zero-bundling **[VI-Patch](https://github.com/ZiZc3/VI-Patch)** (`PPSA38500`) companion and toggle editor downloaded only if you opt in.
- **Engineered around real PS5 hardware ceilings:** Modular packaging stays strictly under PS5's `400 MiB` `PPSA99008` image limit, tuned with `128 MiB` CPU page tables (`cpuPageTableSize`), `320 MiB` flexible memory (`flexibleMemorySize`), Switch 2 zero-SSD-swap Fat/Slim defaults, FW `12.20` `hw.physmem` (`PPRBUG-6864`) safe fallbacks, Rest Mode auto-pause, and non-truncating key/config I/O.
- **Clean open-source discipline:** Complete matching Corresponding Source delivered with every release; zero bundled proprietary DLLs, Sony SDK modules, encryption keys, BIOS files, or copyrighted games.

<br>

<p align="center">
  <img src="docs/images/quicksilver-sec-02.png" width="100%" alt="02 — Belladonna 2.0 Engine · Vulkan RADV · 60↔120 Hz · BFI · Recovery">
</p>

<p align="center">
  <img src="docs/images/quicksilver-belladonna.jpg" width="100%" alt="Belladonna 2.0 for Nightshade 2: Vulkan 1.4 RADV, Hybrid Clean-HUD FG, BFI 0-100%, 60↔120 Hz Auto, Persistent Shader Cache, Adaptive Recovery">
</p>

**[Belladonna 2.0](https://github.com/Oliv3rmoon/Belladonna)** is Nightshade 2's dedicated PS5 Vulkan/RADV graphics and pacing engine — forked from Mihawk's PS5 Mesa/RADV port and rebuilt around closed-loop console telemetry, hardware frame pacing, and **NightMount 2.0** integration:

| Capability | Design |
| --- | --- |
| **True HEN `60 ↔ 120 Hz` & Hardware Pacing** | Exports `EDEN_VIDEOOUT_120HZ` and `PS5_VIDEOOUT_PARAM_JSON` across runtimes with VRR-safe `attribute3` (`0x440040`) for `119.88 Hz` HEN output, pairs with `sceVideoOutSetFlipRate` for locked **40 FPS @ 120 Hz**, **60 FPS @ 120 Hz**, or **30 FPS @ 60 Hz** pacing, and restores `60 Hz` automatically on exit *(host-verified; physical PS5 verification pending)*. |
| **Clarity, Frame Gen & Preset Codes** | `0–100%` Black Frame Insertion (BFI), **Hybrid Clean-HUD** frame generation (`PS5_MihawkGen` compute path preserving menus and HUDs), **Character Guard** anti-ghosting, subtle & curved CRT shaders, live glass frame-time sparkline, and offline shareable **`NS2-B2-...` Preset Codes**. |
| **Belladonna X-Ray ↔ NightMount 2.0** | Optional non-blocking loopback link (`127.0.0.1:10101`) with **NightMount 2.0** feeds real-time SoC temperature, FreeBSD `vm.stats` memory pressure, active storage I/O busy flags, and **bounded proactive `/dev/icc_fan` cooling (`60–85 °C`, auto-restored on exit)** straight into Belladonna's adaptive tuner *(host-verified; PS5 verification pending)*. |
| **Persistent Shader Cache & Safe Launch** | Bounded exit shader-cache flush (`4000 ms` deadline, preventing stall hangs and shader loss), GPU stall watchdog with soft recovery, rotated `.prev.log` / `.prev.txt` crash logs, capped `boot.log`, and automatic **Safe Launch** after 3 consecutive crashes *(with 1-click Crash Safe-Start finalizing for 2.0)*. |

<br>

<p align="center">
  <img src="docs/images/quicksilver-sec-03.png" width="100%" alt="03 — Living Room Interface · 30 Locales · Collections · Setup Doctor">
</p>

<p align="center">
  <img src="docs/images/quicksilver-ui.jpg" width="100%" alt="Nightshade 2 elevated software UI showcase anchored by the sculpted Liquid Mercury 2 mark">
</p>

- **Fast at any library size:** **Jump Back In** & **My Nightshade Card**, custom **Collections**, single-pass `readdir()` artwork indexing (built for 1,000+ game libraries), fast `L2`/`R2` and `A–Z` jump navigation, `.zip`/`.7z`/`.rar` retro archive launching, and **18 offline Nightshade Living Seasons** calendar events (21 seasonal overlays).
- **Built for DualSense:** Unified Project Quicksilver glass in-game sheet with a **live DualSense controller tester**, **per-game button profiles**, Rest Mode auto-pause, and toggleable **auto-pause on PS5 `Create`**; **DualSense Adaptive Triggers** (`GameCube Dual-Stage Click`, `Racing Pedal`, `Shooter Hair-Trigger`), **live DualSense battery % HUD**, **touch hotspots**, **Save-State Thumbnails + Timestamps**, and **In-Game Screenshot Gallery** ("Use as Game Backdrop") are finalizing for Nightshade 2.0 *(PS5 hardware verification pending)*.
- **Online & Couch Multiplayer *(Switch Private Rooms & ping overlay wired; expanded modes finalizing for 2.0 — console network verification pending)*:**
  - **Switch LDN / Eden Rooms:** Private Rooms + live `P42` ping overlay wired; Public Room Browser (HTTPS) + native PS5 DNS resolver fix finalizing for 2.0.
  - **Classic Libretro Netplay *(finalizing for 2.0)*:** LAN & online Host/Join with optional relay and spectator mode across classic cores.
  - **DS Wireless *(finalizing for 2.0)* & Planned Wii U Online:** `melonDS` **Wiimmfi / Custom WFC DNS** + **2-PS5 LAN DS Local Play**; **Pretendo** online configuration reserved alongside the **Planned** Wii U (`Cemu`) slot (user-dumped `otp.bin`/`seeprom.bin` read-only).
  - **Phones as Players 2–4 Controllers *(finalizing for 2.0)*:** Paired LAN mobile `/controller` web pad with virtual D-Pad, buttons, P2–P4 slots, and gyro.
- **Zero-guesswork setup, achievements & 30 complete languages:** **Setup Doctor** read-only auto-discovery (with safe empty-`keys.txt` recovery), standalone `/data/prosperoeden` save compatibility, **RomM** save sync, **RetroAchievements** (Hardcore & Softcore), **30 complete `.po` languages** with RTL and high-contrast accessibility, plus DS `usrcheat.dat` & opt-in safe cheat fetch *(finalizing for 2.0)*.

<br>

<p align="center">
  <img src="docs/images/quicksilver-sec-04.png" width="100%" alt="04 — 34-System Roadmap · Honest Console Verification Status">
</p>

<p align="center">
  <img src="docs/images/quicksilver-roadmap-bar.png" width="100%" alt="Honest PS5 Hardware Verification Breakdown: 1 Console Verified (Switch), 31 In Development, 2 Planned (Wii U and PS3)">
</p>

> Every system in Nightshade 2 displays its real hardware status honestly in-app. Only **Switch** is verified on physical PS5 hardware today; all other systems, multiplayer modes, and hardware bridges remain labeled **In Development** or **Planned** until tested and verified on console.

| Status | Systems | Notes |
| --- | --- | --- |
| **Runs on PS5 today** | **Switch** | Primary verified PS5 target (`PPSA99008`); bring your own legally dumped keys, firmware, and games. |
| **In development (wired in builds)** | **Switch 2**, **GameCube**, **Wii**, **PS2**, **3DS**, **DS**, **Nintendo 64**, **iQue Player**, **PlayStation (PS1)**, **PSP**, **PS Vita**, **NES**, **Famicom Disk System**, **VS. System**, **SNES**, **Satellaview**, **Game Boy**, **Game Boy Color**, **Game Boy Advance**, **Super Game Boy**, **Virtual Boy**, **Pokémon mini**, **Game & Watch**, **Master System**, **Genesis / Mega Drive**, **Sega CD / Mega-CD**, **Game Gear**, **Sega Saturn**, **Dreamcast**, **PC Engine / TurboGrafx-16**, **Neo Geo** *(plus PlayDen Windows PC tile bridge)* | Wired across main `eboot.bin` and five isolated modular child runtimes (`eglantine`, `retro`, `vita3k`, `dolphin`, `pcsx2`/`Crux2`); not yet verified on physical PS5 hardware. |
| **Planned (host diagnostics & research)** | **Wii U**, **PS3** | Host-verified diagnostics and catalog wiring only; PS5 child blockers, RPCN, and GPL boundaries documented transparently in-repo. |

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

<p align="center">
  <img src="docs/images/quicksilver-family-rollout.jpg" width="100%" alt="Project Quicksilver — The Nightshade Family Rollout: Nightshade 2, Dulcamara 3.0 Nocturne, Physalis 2.0 Lantern, Datura 2.0 Moonbeam, Mandrake 2.0 Sovereign, Solanum 1.0 Herbarium, and Petunia 1.0 Resonance">
</p>

Nightshade comes with companion open-source apps and system tools of its own — all upgrading together under **Project Quicksilver** for the unified public release, with published binary downloads and matching Corresponding Source on GitHub Releases (Belladonna's source ships alongside Nightshade releases, Petunia's first public release is upcoming, and NightMount 2.0 launches with Nightshade 2):

| App | What it is | Title ID / Role |
|---|---|---|
| **Nightshade 2** *(this repo)* | Multi-system PS5 emulator hub (**Switch runs on PS5 today**; 31 systems in development, 2 planned). | `PPSA99008` |
| [**Dulcamara**](https://github.com/Oliv3rmoon/Dulcamara) *(was Nightshade Player)* | RPG Maker 2000/2003 (EasyRPG) and Ren'Py 8/7/6 visual novel player — **Dulcamara 3.0: Nocturne** upcoming. | `PPSA75483` |
| [**Physalis**](https://github.com/Oliv3rmoon/Physalis) *(was Nightshade TV)* | Live TV, IPTV playlists, Xtream accounts, MPEG-2 channels, and Plex — **Physalis 2.0: Lantern** upcoming. | `PPSA99003` |
| [**Datura**](https://github.com/Oliv3rmoon/Datura) *(was Nightshade Stream)* | Moonlight PC-to-PS5 game streaming up to 4K and 120 FPS — **Datura 2.0: Moonbeam** upcoming. | `PPSA99002` |
| [**Mandrake**](https://github.com/Oliv3rmoon/Mandrake) *(was Nightshade Station)* | PS1 emulation on SwanStation and Beetle PSX with a cover-flow shelf — **Mandrake 2.0: Sovereign** upcoming. | `PPSA98510` |
| [**Solanum**](https://github.com/Oliv3rmoon/Solanum) ([catalog](https://oliv3rmoon.github.io/Solanum-Catalog/)) | Open-source PS5 homebrew store backed by 154 SHA-256-pinned apps in the open [catalog](https://oliv3rmoon.github.io/Solanum-Catalog/) — **Solanum 1.0: Herbarium** upcoming. | `PPSA76526` |
| [**Petunia**](https://github.com/Oliv3rmoon/Petunia) | Native PS5 internet radio client powered by Radio Browser — **Petunia 1.0: Resonance** upcoming. | `PPSA99017` |
| [**Belladonna 2.0**](https://github.com/Oliv3rmoon/Belladonna) | Nightshade 2's PS5 Vulkan/RADV driver and pacing stack: Mesa RADV through Mihawk's PS5 port, plus closed-loop telemetry, stall recovery, `60 ↔ 120 Hz` HEN switching, BFI, and shader-cache management. | driver library |
| **NightMount 2.0** *(coming with Nightshade 2)* | Drop-in GPL-3.0 Nightshade Edition upgrade of ShadowMountPlus 1.7: Belladonna X-Ray hardware telemetry, bounded proactive `/dev/icc_fan` cooling (`60–85 °C`), ~1.5 MB PS5 Home Screen forwarders (`NSHD00001`–`NSHD00999`), Zero-USB library import, LAN token + `HttpOnly` cookie auth, config recovery, and ShellCore auto-retry *(host-verified; PS5 ELF & console testing pending)*. | PS5 ELF daemon |

**Settings > Apps** gets, updates and opens Physalis, Datura and Mandrake (plus optional PlayDen and VI-Patch companions in Nightshade 2), and Solanum installs the rest; see [Nightshade's apps](docs/INSTALL.md#nightshades-apps). Physalis is based on [ProsperoTV](https://github.com/ThatGuyKalvin/ProsperoTV), Datura on [ProsperoLight](https://github.com/BlackBearRevived/ProsperoLight), Mandrake on darkxex's [SwanStationPS5](https://github.com/darkxex/SwanStationPS5), and Petunia on [ProsperoRadio](https://github.com/bornaradusin/ProsperoRadio); Dulcamara and Solanum are built on Mandrake's frontend.

---

## Install

> [!TIP]
> **Target hardware baseline:** PS5 system software **≤ 13.60** with **Kstuff-NG 1.00 / kstuff-lite** and **NightMount 2.0** (recommended Nightshade Edition upgrade) or **[ShadowMountPlus 1.7beta4](https://github.com/drakmor/ShadowMountPlus/releases/tag/1.7beta4) or newer** (`kstuff` is not currently functional on 14.00+ hardware). NightMount / ShadowMountPlus mounts Nightshade, `/data`, USB, and extended storage directly into the app sandbox. With older setups, Nightshade falls back to its bundled [Lapy](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon) helper over TCP port 9021.

1. Download the release ZIP from [Releases](https://github.com/Oliv3rmoon/Nightshade/releases) (or [nightly insider](https://nightly-insider.nightly-ps5.workers.dev)) and unzip it. Close Nightshade first if updating by hand.
2. Copy `PPSA99008` to `/data/homebrew/PPSA99008` on the PS5 (or any folder NightMount / ShadowMountPlus scans, such as `/mnt/usb0/homebrew/PPSA99008`).
3. Ensure your ELF loader is listening on TCP port 9021 for menu updates and fallback elevation.
4. Place your own legally dumped keys, firmware, BIOS (where needed), and games in your **game files folder** ([layout guide](docs/INSTALL.md#game-files-folder)) on internal, M.2, external, or USB storage.
5. Open **Nightshade 2**, go to **Settings > Game files**, pick your folder (default `/data/prosperoeden` for non-destructive compatibility with existing saves), then reopen Nightshade and open **Library**.

---

## Guides and docs

<a name="game-files-folder"></a><a name="app-data"></a><a name="updating"></a><a name="going-back-to-the-previous-version"></a><a name="moving-save-data"></a><a name="mods"></a><a name="quick-start-with-romm"></a><a name="download-sources"></a><a name="romm"></a><a name="save-sync"></a><a name="romm-1"></a><a name="performance-settings"></a><a name="frame-generation"></a><a name="post-processing"></a><a name="profiles"></a><a name="settings-per-game"></a><a name="button-mapping"></a><a name="language-and-accessibility"></a><a name="upgrading-from-an-earlier-alpha"></a><a name="roadmap"></a>

| Guide | What is in it |
|---|---|
| [Game files, app data and updates](docs/INSTALL.md) | Folder layout, settings/saves/logs paths, USB backup & restore, updating and rollback, Nightshade's family apps |
| [Settings](docs/SETTINGS.md) | Performance presets, graphics, frame generation, post-processing, per-game profiles, button mapping, languages & accessibility *(updated for Nightshade 2 at release)* |
| [Save data](docs/SAVES.md) | Moving save data in and out, standalone `/data/prosperoeden` compatibility, and save sync |
| [Multiplayer](docs/MULTIPLAYER.md) | Switch LDN private rooms and multiplayer networking setup *(expanded for 2.0 multiplayer modes at release)* |
| [Download sources and RomM](docs/DOWNLOADS.md) | Connecting a RomM server or local source and managing the download queue |
| [Themes](docs/THEMES.md) | Built-in themes, contrast, and appearance *(updated for Project Quicksilver & Living Seasons at release)* |
| [Wallpapers](docs/WALLPAPERS.md) | Custom backgrounds, folder paths, and supported image formats |
| [Building](docs/BUILDING.md) | Building from source and verifying release packages |
| [Changelog](docs/CHANGELOG.md) | Release-by-release change history |
| [Roadmap](docs/ROADMAP.md) | Full 34-system roadmap (`1` verified / `31` in development / `2` planned) and console verification status |

### In-game shortcuts

| Shortcut | Action |
|---|---|
| Touchpad + R1 | Show / hide the performance HUD |
| Touchpad + L1 | Open unified Quicksilver in-game sheet / end game cleanly and flush shader cache |

---

## Support and reports

<a name="issues-and-reports"></a>

- **Feature or game requests:** [open a request](https://github.com/Oliv3rmoon/Nightshade/issues/new/choose) or ask in **[nightly on Discord](https://discord.gg/pSqgRU3YP9)** (`#requests`).
- **Bug reports:** Open an issue with the game/title ID, Nightshade version, PS5 model & firmware (`≤ 13.60`), jailbreak / NightMount / ShadowMountPlus version, settings used, and your exported diagnostics log folder (`nightshade-diag-…`).
- **Support development:** [buy me a coffee](https://buymeacoffee.com/oliv3rmoon).

**No piracy.** Nightshade is strictly for games, keys, firmware, and BIOS you legally own and dumped yourself. Requests or links to copyrighted files are removed.

---

## Built on

Nightshade is an unofficial open-source project built on **ProsperoEden** by BlackBearReloaded and its contributors, the PS5 port of the **Eden** emulator, alongside the open-source emulator cores behind each roadmap system. Neither upstream project endorses Nightshade. Many thanks to everyone whose work makes this possible:

- **[Eden](https://github.com/eden-emulator/mirror)** and its contributors, plus Takoroka's `eden-nx2` and the open-source Switch 2 runtime ecosystem.
- **Mihawk**, for [PS5 Mesa](https://github.com/mihawk-99/PS5_Mesa), [PS5 Vulkan](https://github.com/mihawk-99/PS5_Vulkan) (which Belladonna forks), [PS5 MihawkGen](https://github.com/mihawk-99/PS5_MihawkGen), and the Game Forwarder of [PS5 RetroArch](https://github.com/mihawk-99/PS5_RetroArch).
- **BlackBearReloaded**, for the PS5 Native App Boilerplate and `ps5-opengl`.
- **Press5elect**, for **Crux2** (`pcsx2-ps5`) PS2 child runtime architecture and attribution.
- **[PlayDen](https://github.com/leolobato/playden-ps5)** (`leolobato`) & **[prospero-win](https://github.com/mpereiraesaa/prospero-win)** (`mpereiraesaa`) for external Windows tile bridge compatibility, and **[VI-Patch](https://github.com/ZiZc3/VI-Patch)** (`ZiZc3`, opt-in upstream companion only; never bundled).
- **[ps5-vulkan](https://github.com/mpereiraesaa/ps5-vulkan)** by mpereiraesaa, **[ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus)** by drakmor (which NightMount 2.0 forks under GPL-3.0), **[nsz](https://github.com/nicoboss/nsz)** by nicoboss, **[RomM](https://github.com/rommapp/romm)**, and the open-source **Dolphin**, **libretro**, **ares**, **Azahar**, **melonDS**, **Vita3K**, and **Cemu** communities (full upstream notices and licenses ship in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) with each release).
- **ProsperoTV, ProsperoLight, SwanStationPS5, and ProsperoRadio**, which Physalis, Datura, Mandrake, and Petunia are based on (see [the family](#apps)).

<details>
<summary>Elevation credits</summary>

Filesystem elevation uses [PS5-Lapy-JB-Daemon](https://github.com/ArkSama/PS5-Lapy-JB-Daemon), created by ArkSama. Nightshade follows the cooperative owned-root design and implementation of the Lapy fork made for ProsperoEden by BlackBearReloaded, which is based on [mpereiraesaa's cooperative helper](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon). The build pins that source, builds its exact-title one-shot helper without local payload changes, verifies the upstream-generated manifest, and includes the resulting ELF in the release. The donor-release and firmware 13.60 fixes pinned here were merged upstream in [PS5-Lapy-JB-Daemon PR #48](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon/pull/48) and [PR #49](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon/pull/49). The pinned `57fcc19` helper also includes the guarded target-lifetime and fail-closed accounting changes from [PR #50](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon/pull/50). The previous `54a095c` helper passed five automated launch/elevate/close cycles on firmware 6.02 and five on 12.70 with root access and balanced donor references. The pinned helper completed the target-exit stress and a full one-shot elevation on firmware 12.70; it still requires an attended qualification run on firmware 6.02.

</details>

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
