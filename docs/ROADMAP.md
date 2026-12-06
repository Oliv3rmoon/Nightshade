# Nightshade 2 — Release Pace & Roadmap

[← Back to README](../README.md) · [Changelog](CHANGELOG.md) · [Open issues](https://github.com/Oliv3rmoon/Nightshade/issues)

<p align="center">
  <img src="images/quicksilver-release-pace.jpg" width="100%" alt="The Nightshade Family — Official PS5 Release Pace and Release Roadmap">
</p>

## Official Release Pace (Project Quicksilver & Steady-State Cadence)

Nightshade 2 (`PPSA99008`) launches as **Wave 4: Flagship Finale** of the 4-wave **Project Quicksilver** rollout, then runs on the **Bi-weekly Flagship** lane (**Weeks 1 & 3** of the 4-week rotating drop calendar) so community fixes ship quickly while leaving real time for physical PS5 testing.

### Phase 1 — Initial Project Quicksilver Rollout (4 Waves · ~2 Weeks)

| Wave | Apps Shipping | Status | Public Solanum Launch |
| :--- | :--- | :--- | :--- |
| **Wave 1: Foundation** | **Solanum 1.0: Herbarium** + **NightMount 2.0** | **LIVE Public + Insiders** | Live now ([GitHub 1.0.0](https://github.com/Oliv3rmoon/Solanum/releases/tag/1.0.0)) |
| **Wave 2: Media & Stream** | **Datura 2.0**, **Physalis 2.0**, **Petunia 1.0** | **LIVE on Nightly Insiders** | **~Dec 8** (1-click in Solanum) |
| **Wave 3: VNs & Classics** | **Dulcamara 3.0: Nocturne**, **Mandrake 2.0: Sovereign** | **LIVE on Nightly Insiders** | **~Dec 8** (1-click in Solanum) |
| **Wave 4: Flagship Finale** | **Nightshade 2.0.0 × Belladonna 2.0** (+ optional `dolphin`/`cemu`/`pcsx2` packs) | **LIVE on Nightly Insiders** | **~Dec 10** (1-click in Solanum) |

### Phase 2 — Ongoing Rotating Weekly Drops

| Cycle Week | Public Drop | Focus |
| :--- | :--- | :--- |
| **Week 1** | **Nightshade 2** + **NightMount** | Major emulator/runtime milestone + mount/telemetry updates |
| **Week 2** | **Dulcamara** + **Solanum** | VN/RPG engine updates & store/catalog refresh |
| **Week 3** | **Nightshade 2** *(minor)* + **Mandrake** + **Datura** | Emulator polish + PS1 & 4K/120 streaming monthly drop |
| **Week 4** | **Dulcamara** *(minor)* + **Physalis** + **Petunia** | VN/RPG polish + IPTV & internet radio monthly drop |

- **24–48h Emergency Hotfixes:** Out-of-band anytime for crashes, Rest Mode / kernel panics, broken mounts, or firmware/`kstuff` shifts.
- **Nightly Insider Early Access (3–5 days early):** Verified `nightly` Discord Insiders receive every release at **[nightly-insider.nightly-ps5.workers.dev](https://nightly-insider.nightly-ps5.workers.dev)** alongside complete GPL-3.0 Corresponding Source.
- **Public Distribution:** Waves 2–4 install **1-click inside Solanum** via `https://nightly-store.nightly-ps5.workers.dev` (SHA-256 pinned in `Solanum-Catalog`, public GPL-3.0 source at `/v1/source/nightshade/<tag>/`).

### Queued for Nightshade `2.0.1` *(Next Bi-Weekly Cycle)*
- **Direct in-app updates (`nightly-store` + optional Insider code):** Wire Nightshade's built-in **Update now** checker directly to `https://nightly-store.nightly-ps5.workers.dev` for public releases plus an optional **Insider code** setting (`POST /v1/updates`) for 3–5 day Insider Early Access updates right inside Nightshade 2 (SHA-256 verified, zero FTP).
- **VRAM & TextureCache tuning (`VK_ERROR_OUT_OF_DEVICE_MEMORY`):** Lower `TextureCache` GC eviction headroom and fix BC3/ASTC compressed-quality deferred-layout sampling & background decode stalls reported on memory-intensive Switch titles (such as *Tomodachi Life*).
- **Video / Save-IPC stability:** Investigate and resolve post-autosave black-screen hangs on titles such as *Hyrule Warriors: Age of Calamity* (`fsp-srv` SaveData IPC handling and bounded FFmpeg/`nvdec` worker thread caps).
- **Insider hardware confirmation:** Promote host/SDK-verified v2.0 systems, Belladonna 2.0 `60 ↔ 120 Hz` / BFI / Clean-HUD FG, DualSense triggers, and multiplayer modes based on real physical PS5 logs.

---

## Feature & System Status

What is planned for Nightshade, and where each piece stands. Each item, or each part of one, carries a status:

- **Built** - in the code and passing its tests on a computer. Not yet confirmed on a PS5.
- **In progress** - being designed or written now.
- **Planned** - decided, not started.
- **Investigating** - it first has to be found out whether, or how, it can be done.

Nothing on this page counts as working until a tester has run it on a console. Nightshade runs Switch games today. Switch 2 support is in experimental test builds, and no Switch 2 game has run on a PS5 yet (see the [README](../README.md)). Every other system on this page is in development or planned.

## Nightshade 2: one library for every system

### Firmware, loader and Belladonna 2.0 baseline

- **PS5 system software & loader:** Targets **FW ≤ 13.60** with **Kstuff-NG 1.00 / kstuff-lite** and **NightMount 2.0** (recommended, bundled in Solanum 1.0) or **ShadowMountPlus 1.7beta4+**. `kstuff` is not currently functional on `14.00+` hardware.
- **Belladonna 2.0 & packaging ceilings:** Enforces `< 400 MiB` default `PPSA99008` app-image size (`<= 176.0 MiB` `PT_LOAD` per ELF), `320 MiB` `flexibleMemorySize`, `128 MiB` `cpuPageTableSize`, dynamic `60 ↔ 120 Hz` refresh switching, `0–100%` BFI, Hybrid Clean-HUD frame generation, `32 MiB` descriptor slab cache, `Safe` preset exact GPU accuracy, and bounded `4000 ms` shader-cache flush on exit (see [Belladonna Roadmap](https://github.com/Oliv3rmoon/Belladonna/blob/nightshade/docs/ROADMAP.md)).

### System catalog

The system picker shows all 34 roadmap entries with their current status. Each system has its own game folder. Planned systems can list files and cover art while their engines are being integrated.

| Status | Systems |
| --- | --- |
| Runs on PS5 | Nintendo Switch |
| In development | Nintendo Switch 2, Wii U *(optional `Nightshade-Pack-cemu.zip` child runtime; PS5 hardware playback pending)*, GameCube, Wii, PlayStation 2, Nintendo 3DS, Nintendo DS, Nintendo 64, iQue Player, PlayStation, PSP, PlayStation Vita, NES, Famicom Disk System, VS. System, SNES, Satellaview, Game Boy, Game Boy Color, Game Boy Advance, Super Game Boy, Virtual Boy, Pokémon Mini, Game & Watch, Master System, Genesis / Mega Drive, Sega CD / Mega-CD, Game Gear, Sega Saturn, Dreamcast, PC Engine / TurboGrafx-16, Neo Geo AES |
| Planned | PlayStation 3 |

### Library and launcher

- **Navigation that does what the thumb did** - one push of the stick is one step, even when the stick rests right at the edge of a press, and a held direction repeats on a fixed beat that a slow frame cannot rush or drag. The D-pad and L1/R1 keep the same beat. *Built.*
- **Menu sounds that keep up** - moving fast restarts a tick with a short fade instead of stacking copies of it, a sound that has to make room for another fades out instead of clicking, and a sound asked for twice in one frame plays once. *Built.*
- **Smoother motion** - the built-in launcher uses the display's refresh period to smooth small variations in presentation timing and count missed refreshes. Focus rings respond quickly while lists and panels settle at their own pace. Reduce motion moves the selection and lists immediately and keeps the fades. Controller repeat and service polling use their own timing. Physical display verification is pending.
- **Automatic cover art** - opt in with an [HTTPS cover provider](COVER_ART.md#artwork-from-an-https-provider). Nightshade checks Switch title IDs or the SHA-256 of supported single-file media, fetches artwork while browsing, and keeps manual and local artwork first. *Built and host-tested. Provider setup and console verification are pending.*
- **Browser transfer & phone virtual controller** - pair with the launcher's QR screen, select a game file and resume from the last saved byte after a connection drop. Nightshade checks SHA-256 before publishing the game in the selected library folder. The paired HTTPS page also offers recent gameplay screenshots for the active profile, the Nightshade run stage log, and a token-authenticated `/controller` virtual pad (P2–P4 slots, gyro, and touch surface). From a supported classic game's details, pair to download or send a verified battery snapshot for that game and the active saved profile. Applying a sent backup requires confirmation on the console and keeps the previous save for recovery. *Host-tested. PS5 verification is pending.*
- **Game cases in 3D** - the focused Nightshade Home shelf cover and game details show the current artwork in perspective with a visible spine. Reduce motion and high contrast use flat artwork. *Built and host-tested.*
- **Collections** - create named groups across consoles from the Library. Add or remove games in their quick settings or game details. Collections are saved per player profile. *Built and host-tested.*
- **Continue & Screenshots Gallery** - a cross-system wall of up to eight recent games with available play time, save-state PNG thumbnails with UTC timestamps, and classic save-on-exit status. Quick Sheet `Take Screenshot` saves PNGs into `/data/prosperoeden/screenshots/<slug>/`, browseable in the Screenshots Gallery with "Use as Game Backdrop". Software-rendered classics and locally installed Switch games can show a profile-scoped gameplay thumbnail after a clean exit. Supported classics also offer verified frame resume after Save and return, with an explicit Play choice. *Built and host-tested; physical PS5 verification pending.*
- **Other launchers** - a different launcher can be installed as a pack, with the built-in one always kept as the way back. *Built, and in releases as an experimental feature since v1.003.* A ready-made alternative front end offered as a download from inside the app, checked against a published checksum and resumable if the connection drops. *Investigating.*
- **Signed releases and rollback** - a build configured with the publisher key verifies the Ed25519 signature on the release checksums before offering a stable update or test build. The local rollback code verifies both signed revisions and their files before offering or restoring the previous version. The recovery tests passed with interrupted changes and preserved unrelated player data. Production signing, the in-app rollback control, and console testing are pending.
- **Controls shown on the controller & DualSense Adaptive Triggers** - the Switch launcher's global and per-game Button mapping screens and the classic pause menu highlight the selected physical button on a shared original controller diagram, alongside per-game button remaps/turbo, touch hotspots (`0.0..1.0` for DS/3DS/Wii U), DualSense touchpad-to-Switch-touchscreen mapping, live DualSense battery % HUD, and Adaptive Trigger presets (`Off`, `GameCube Dual-Stage Click`, `Racing Pedal`, `Shooter Hair-Trigger`, reset cleanly to `Off` on exit). Physical PS5 checks remain pending.
- **Local & online multiplayer** - signed-in controllers use separate ports, up to the limit of each core; Switch LDN private/public rooms include `sceNetResolver*` PS5 hostname support; Classic Libretro Netplay (`TCP 55435` host/join/relay/spectator), DS Wi-Fi (`Off`, `Wiimmfi`, `Custom WFC DNS`, `Local LAN 2-PS5`), and Wii U `Pretendo` / `Nintendo` (read-only user-dumped `otp.bin`/`seeprom.bin` diagnostics) are wired and host-tested. Physical PS5 verification is pending.
- **System icons** - simple hardware outlines in the library picker (zero console-maker logos). *Built.*
- **Every line in your language** - a release build stops when a launcher line is untranslated across all 30 `.po` catalogs (`1,465` strings verified). *Built.*

### Setup and settings

- **A setup check for every system** - highlight a system in the Library picker and press Square, or open **Setup Doctor** to inspect unified paths, read-only auto-discovery, zero-byte `keys.txt` recovery, and Wii U `otp.bin`/`seeprom.bin` online readiness. *Built and host-tested.*
- **Folders and defaults for every system** - Classic Game settings supports defaults per system and player profile, with resettable per-game overrides. Press Triangle within Game settings to open System defaults. *Built and host-tested.*

### Playing

- **Switch graphics recovery & Crash Safe-Start** - after a renderer initialization or graphics-memory failure, or `>= 2` consecutive crashes, the Home error offers a 1-click **Crash Safe-Start** (disabling mods, cheats, and overrides for that session). Physical PS5 verification is pending.
- **One pause menu on every system** - press Touchpad + L1 for game settings, save-state PNG thumbnails/timestamps, DualSense live tester, and button mapping on supported classic cores and Switch (OpenGL and Vulkan). Physical PS5 hardware playback checks are pending.
- **Undo a save-state load** - after restoring a state in a classic core, press Square in the pause menu to return to the point immediately before the load. *Built and host-tested.*
- **Classic battery save snapshots** - Nightshade keeps a verified copy before play and another after a successful save on exit. *Built and host-tested.*
- **Additional game folders & automatic refresh** - scan directories per console and refresh idle folders cleanly. *Built and host-tested.*
- **Classic ROM archives** - ZIP, 7z, and RAR files for supported classic systems open through their existing cores in memory. *Built and host-tested.*
- **Core options** - choose defaults per classic system and player profile, then override per game. *Built and host-tested.*
- **Achievements** - RetroAchievements for NES, SNES, Game Boy, Game Boy Color, and Game Boy Advance cartridges (Softcore & Hardcore). *Built and host-tested; physical PS5 testing pending.*
- **Picture for the classics** - Integer/Fit scaling, CRT scanlines, curved CRT, BFI, and handheld LCD grid. *Built and host-tested.*
- **NES HD packs** - optional FCEUmm core loads Mesen-format PNG graphics at up to 4× from `.hdpack`. *Built and host-tested; PS5 verification pending.*
- **Game Boy, Game Boy Color, Game Boy Advance & Super Game Boy** - mGBA core wired with SGB palettes and borders. *Built and host-tested; PS5 verification pending.*
- **VS. System & Satellaview** - Mesen and Mesen-S cores wired with coin slots, DIP switches, and `.bs` pack support. *Built and host-tested; PS5 verification pending.*
- **Nintendo 64, Virtual Boy, Pokémon Mini & Game & Watch** - `mupen64plus_next`, Beetle VB, PokeMini, and GW cores wired and host/SDK-verified. *PS5 verification pending.*
- **Switch 2** - launched via isolated modular child runtime (`eglantine`, [EglantinePS5](https://github.com/heydemoura/EglantinePS5)), off by default, labelled in development, with zero-SSD-swap safe defaults and `hw.physmem` (`PPRBUG-6864`) safe fallbacks. *Built and host/SDK-verified; physical PS5 verification pending.*
- **Isolated modular child runtimes (`eglantine`, `retro`, `vita3k`, `dolphin`, `cemu`, `pcsx2`)** - heavy consoles run as isolated child `eboot.bin` runtimes that Nightshade launches and returns from one system at a time, keeping the main `PPSA99008` app image under `400 MiB`. *Built and host/SDK-verified; physical PS5 verification pending.*
- **Nintendo 3DS** - Azahar core runs inside the slim `retro` child runtime (`runtimes/retro/eboot.bin`). *Built and host/SDK-verified; physical PS5 gameplay pending.*
- **Wii U (`Nightshade Cemu`)** - identifies `.wuhb`, `.wua`, `.wud`, `.wux`, `.rpx`, and unpacked `Code/Content/Meta` folders; ships as optional modular child pack `Nightshade-Pack-cemu.zip` (MPL-2.0) integrating Belladonna 2.0 RADV, `PS5_MihawkGen` clean-HUD frame generation, Nightshade handoff v2, and read-only `Pretendo`/`Nintendo` `otp.bin`/`seeprom.bin` diagnostics. *Built and host/SDK-verified; physical PS5 playback pending.*
- **GameCube and Wii (`Nightshade Dolphin`)** - reads disc headers (including GCZ/WBFS) and `.dol` programs; ships as optional modular child pack `Nightshade-Pack-dolphin.zip` with non-destructive `/data/porpoise` save fallback. *Built and host/SDK-verified; physical PS5 verification pending.*
- **iQue Player (`ares`)** - wired via pinned `ares` iQue interpreter adapter with Joybus controller mapping and per-profile saves. *Host/SDK build checks passed; physical PS5 verification pending.*
- **PlayStation 2 (`pcsx2` / Crux2)** - ships as optional modular child pack `Nightshade-Pack-pcsx2.zip` using Press5elect's Crux2 PS5 port with per-game `ThreadLayout` overrides and `PS5_VIDEOOUT_PARAM_JSON` 120 Hz export. *SDK build/link checks passed; physical PS5 verification pending.*
- **PlayStation, PSP & PS Vita** - SwanStation (`ps1`), PPSSPP (`psp`), and slim `vita3k` child runtime (`psvita`) wired and host/SDK-verified. *Physical PS5 verification pending.*
- **Master System, Game Gear, Genesis / Mega Drive, Sega CD / Mega-CD, Sega Saturn, Dreamcast, PC Engine / TurboGrafx-16 & Neo Geo AES** - Gearsystem, BlastEm, Beetle Saturn, Flycast, Beetle PCE, and Geolith cores wired and host/SDK-verified. *Physical PS5 verification pending.*
- **Nintendo DS (`melonDS DS`)** - wired with read-only DS `usrcheat.dat`/`.txt`/`.mch` parser, opt-in bounded online cheat fetch, and DS Wi-Fi presets (`Off`, `Wiimmfi`, `Custom WFC DNS`, `Local LAN 2-PS5`). *Host/SDK-verified; physical PS5 verification pending.*
- **PlayStation 3** - shared Library identifies PS3 PPU ELF homebrew with host-side RPCS3 runner diagnostics; console runtime remains *Planned*.

### Trust

- **Compatibility reports** - an optional report when a supported game ends. **Not now** is selected first. *Built and host-tested. A public deployment and PS5 verification are pending.*
- **Builds that check themselves** - package `< 400 MiB`, ELF `PT_LOAD <= 176.0 MiB`, 16 KiB alignment, 0 weak imports, non-destructive `keys.txt`, and binary hygiene checks run on every build. *Built.*
- **A status on every system** - the system picker and game details show whether the system runs on PS5, is in development or is planned. *Built.*

## Switch

These items carry over from the earlier roadmap and remain tracked alongside `2.0.x`:

- **FPKG support** - install Nightshade as a fake package, alongside the current homebrew folder install.
- **More performance** - CPU and GPU work to keep demanding games at their target frame rate: short stutters on area loads, heavy cutscenes, and docked-mode scaling.
- **More reliable game loading** - a game that hangs while it loads can be left with Touchpad + L1; persistent hangs remain tracked from tester `nightshade-diag-…` logs.
- **Game names in the menu's language** - prefer the localized title matching the active menu language, including titles from installed updates.
- **Real Joy-Cons and Pro Controllers (investigation)** - investigate wired USB Pro Controller support alongside DualSense.
- **Keyboard as a controller** - map a USB keyboard's keys to game buttons.
- **Multiplayer with Eden on other systems (investigation)** - cross-platform version-matched Eden room play.
- **DualShock 4 controllers** - support DualShock 4 controllers alongside DualSense for local multiplayer.
- **Controller type for each player** - select Pro Controller, dual/single Joy-Con, GameCube, or Handheld mode per player port.
- **Better OpenGL performance** - faster OpenGL renderer paths and tuning options.
- **More game compatibility** - validate more games on physical PS5 consoles and fix crashes/regressions from community logs.
