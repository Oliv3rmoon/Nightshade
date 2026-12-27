<h1 align="center">Nightshade</h1>

<p align="center">Play your own Nintendo Switch games on a PS5 that runs homebrew. More systems are in testing.</p>

<p align="center">
  <a href="https://github.com/Oliv3rmoon/Nightshade/releases/latest"><img src="https://img.shields.io/badge/public%20release-v1.500.000-e82252?labelColor=12131b" alt="Public release: v1.500.000"></a>
  <a href="https://nightly-insider.nightly-ps5.workers.dev"><img src="https://img.shields.io/badge/insider%20test-v2.000.015-924eff?labelColor=12131b" alt="Insider test build: v2.000.015"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0--or--later-6b7280?labelColor=12131b" alt="License: GPL-3.0-or-later"></a>
  <a href="https://discord.gg/pSqgRU3YP9"><img src="https://img.shields.io/badge/chat-Discord-924eff?logo=discord&logoColor=white&labelColor=12131b" alt="Chat on Discord"></a>
</p>

<p align="center">
  <img src="docs/images/ns2-home.jpg" width="100%" alt="The Home screen of Nightshade 2: the chosen game's name, Play and Game settings, and the covers of the other games on a dark floor under a red crystal flower.">
</p>

<p align="center"><sub>Home in Nightshade 2, drawn on a computer by the launcher's own code. The games in it are made up.</sub></p>

## Which version to get

| | Nightshade 1.5 | Nightshade 2 |
| --- | --- | --- |
| Version | [v1.500.000](https://github.com/Oliv3rmoon/Nightshade/releases/tag/v1.500.000), November 22, 2026 | v2.000.015, December 26, 2026 |
| Who can get it | Everyone | Insiders of the [nightly Discord](https://discord.gg/pSqgRU3YP9), at [nightly insider](https://nightly-insider.nightly-ps5.workers.dev) |
| What it plays | Switch | Switch, with players for more systems in testing |
| Diagnostics reports | None | [Always on](#nightshade-2-sends-diagnostics-reports) |

Nightshade 2 was planned for the public around December 10. It isn't ready: testers still report games that freeze or don't start. There is no new date. It becomes public when those problems are under control, and this page will say so.

Every build is checked on a computer first. How it does on a PS5 is known only from the people who try it. The reports behind the table below come from earlier versions and from Nightshade 2, not from v1.500.000 itself.

## What runs on a PS5

"Runs" here means that somebody has played it on a real PS5. Passing tests on a computer doesn't count.

| System | Where it stands |
| --- | --- |
| **Switch** | Runs. Some games play at full speed, some stutter, and some freeze or don't start. |
| **Wii U** | In testing, in Nightshade 2 with a separate download. One tester has played *The Legend of Zelda: Breath of the Wild* and reported problems with controls, menus, mods and the Stasis rune. The newest download changes the controls, menus and mods; nobody has confirmed those changes on a PS5 yet. The cause of the Stasis problem isn't known. |
| **Switch 2**, **Nintendo 3DS** | In Nightshade 2, but don't count on them. None of the games testers reported on got as far as playing. |
| **DS, N64, NES, SNES, Game Boy family, PS1, PSP, PS Vita, Sega and other classic systems** | In Nightshade 2. They pass tests on a computer. No play on a PS5 is confirmed yet. |
| **GameCube, Wii, PlayStation 2** | In development. Nothing to download yet. |
| **PlayStation 3** | Research only. |

The [roadmap](docs/ROADMAP.md) has the details for each part, and the [changelog](docs/CHANGELOG.md) says what changed in each public release.

## Where the source code is

Nightshade is licensed under GPL-3.0-or-later. Since December 4, 2026 this branch holds only the documentation. The code comes with each build:

- **v1.500.000:** `Nightshade-1.500.000-source.tar.gz` and `Belladonna-1.0-871f66e-source.tar.zst` on [its release page](https://github.com/Oliv3rmoon/Nightshade/releases/tag/v1.500.000), or the tag [`v1.500.000`](https://github.com/Oliv3rmoon/Nightshade/tree/v1.500.000) in this repository.
- **Nightshade 2:** the matching source archive is next to the current build on the insider download page.

Each release has a `SHA256SUMS` file to check the download against. [Building](docs/BUILDING.md) explains how to make a build yourself.

## Nightshade 2 sends diagnostics reports

From v2.000.012 on, Nightshade 2 automatically sends diagnostics reports while it is open: the PS5 model and system version, settings, which games are started, performance, errors and crashes. **This can't be turned off.** By downloading, installing or updating those builds you accept [the terms](https://nightly-insider.nightly-ps5.workers.dev/terms).

The reports carry a random number. They don't carry your name, account, file names or saves, and they are deleted after 90 days, or sooner if you ask in a private ticket, with the Report number from the app's settings. Recovery copies can last up to 30 days longer.

Since v2.000.011 it also sends hourly counts of starts and problems. These carry no number for you or your console, and only totals are kept, for 30 days.

The code that sends all this is in the source archive. v1.500.000 has none of it.

## Install

You need a PS5 on system software **13.60 or lower** with a homebrew setup: **Kstuff-NG 1.00** or **kstuff-lite**, and [ShadowMountPlus 1.7beta4](https://github.com/drakmor/ShadowMountPlus/releases/tag/1.7beta4) or newer, or NightMount 2.0, which comes with [Solanum 1.0](https://github.com/Oliv3rmoon/Solanum/releases/tag/1.0.0). You also need your own games, keys and firmware, dumped from a console you own. None of them come with Nightshade.

1. Download `Nightshade-v1.500.000.zip` from [Releases](https://github.com/Oliv3rmoon/Nightshade/releases/latest) and unzip it. Insiders take the newest build from [nightly insider](https://nightly-insider.nightly-ps5.workers.dev) instead. If Nightshade is already installed, close it and back up `/data/prosperoeden` first.
2. Copy the folder `PPSA99008` to `/data/homebrew/PPSA99008` on the PS5, or to another folder your mount tool searches, such as `/mnt/usb0/homebrew/PPSA99008`. Set it and everything in it to `777`.
3. Have your ELF loader listening on TCP port 9021. Nightshade uses it for updates from the menu.
4. Put your keys, firmware and games into the [game files folder](docs/INSTALL.md#game-files-folder).
5. Open Nightshade, choose that folder under **Settings > Game files**, open Nightshade again and go to **Library**.

[Solanum](https://github.com/Oliv3rmoon/Solanum), our homebrew store, can install Nightshade too. It still offers the older v1.010.007: after installing that one, open Nightshade and choose **Update now** to get v1.500.000. Nightshade 2 is not in Solanum.

<p align="center">
  <img src="docs/images/ns2-library.jpg" width="49%" alt="The Library in Nightshade 2: a grid of covers with the chosen game outlined in red.">
  <img src="docs/images/ns2-settings.jpg" width="49%" alt="Settings in Nightshade 2: the sections on the left, the chosen section on the right.">
</p>

## Guides

<a name="game-files-folder"></a><a name="app-data"></a><a name="updating"></a><a name="going-back-to-the-previous-version"></a><a name="moving-save-data"></a><a name="mods"></a><a name="quick-start-with-romm"></a><a name="download-sources"></a><a name="romm"></a><a name="save-sync"></a><a name="romm-1"></a><a name="performance-settings"></a><a name="frame-generation"></a><a name="post-processing"></a><a name="profiles"></a><a name="settings-per-game"></a><a name="button-mapping"></a><a name="language-and-accessibility"></a><a name="upgrading-from-an-earlier-alpha"></a><a name="roadmap"></a>

These guides were written for Nightshade 1.5, with a few early notes on Nightshade 2. Nightshade 2's own guides are in its source archive.

| Guide | What is in it |
|---|---|
| [Game files, app data and updates](docs/INSTALL.md) | Folders, saves, logs, USB backup, updating and going back |
| [Settings](docs/SETTINGS.md) | Performance, graphics, frame generation, button mapping, languages, accessibility |
| [Save data](docs/SAVES.md) | Moving saves in and out, and save sync |
| [Multiplayer](docs/MULTIPLAYER.md) | Switch local wireless through shared rooms; experimental, not confirmed on a PS5 |
| [Download sources and RomM](docs/DOWNLOADS.md) | Your own server as a source for your games |
| [Themes](docs/THEMES.md) and [wallpapers](docs/WALLPAPERS.md) | Changing how the launcher looks |
| [Building](docs/BUILDING.md) | Making a build from source |
| [Roadmap](docs/ROADMAP.md) and [changelog](docs/CHANGELOG.md) | What is planned and what has changed |

<a name="in-game-shortcuts"></a>

In a Switch game, press the left half of the touchpad together with **R1** to show or hide the performance display. Together with **L1**, Nightshade 1.5 **ends the game** and goes back to the Library, and Nightshade 2 opens the game menu.

## Help and reports

<a name="issues-and-reports"></a>

- **Something is broken:** [open an issue](https://github.com/Oliv3rmoon/Nightshade/issues/new/choose) or tell us [on Discord](https://discord.gg/pSqgRU3YP9). Say which game, which Nightshade version, your PS5 model and system software, and what happened. Add the logs: in Nightshade 2, press **Square** in **Settings > Diagnostics > Back up to USB** and send the `nightshade-diag` folder it makes; in 1.5, send `/data/prosperoeden/logs`. Don't send a full backup, because it holds your saves and can hold your keys.
- **You want something:** use the same form, or `#requests` on Discord.
- **A security problem:** please [report it privately](SECURITY.md).

Requests for games, keys, firmware or BIOS files, and links to them, are removed.

<a name="apps"></a>

## Other apps from us

| App | What it does | Public version |
|---|---|---|
| [Solanum](https://github.com/Oliv3rmoon/Solanum) | Homebrew store; comes with NightMount 2.0 | 1.0.0 |
| [Dulcamara](https://github.com/Oliv3rmoon/Dulcamara) | RPG Maker and Ren'Py games | v2.1.6 |
| [Physalis](https://github.com/Oliv3rmoon/Physalis) | Live TV and IPTV | 01.002.005 |
| [Datura](https://github.com/Oliv3rmoon/Datura) | Streaming games from a PC | 01.001.002 |
| [Mandrake](https://github.com/Oliv3rmoon/Mandrake) | PS1 games | 1.6.1 |
| [Belladonna](https://github.com/Oliv3rmoon/Belladonna) | Nightshade's PS5 graphics driver | Comes with Nightshade |

## Built on

Nightshade is unofficial and stands on other people's work. Its Switch player comes from **ProsperoEden** by BlackBearReloaded and its contributors, the PS5 port of the **Eden** emulator. The other systems use open-source emulators; the main ones are named below. None of these projects endorses Nightshade. Thank you to everyone who made them:

- **[Eden](https://github.com/eden-emulator/mirror)** and its contributors, plus Takoroka's `eden-nx2` and the open-source Switch 2 runtime ecosystem.
- **Mihawk**, for [PS5 Mesa](https://github.com/mihawk-99/PS5_Mesa), [PS5 Vulkan](https://github.com/mihawk-99/PS5_Vulkan) (which Belladonna forks), [PS5 MihawkGen](https://github.com/mihawk-99/PS5_MihawkGen), and the Game Forwarder of [PS5 RetroArch](https://github.com/mihawk-99/PS5_RetroArch).
- **BlackBearReloaded**, for the PS5 Native App Boilerplate and `ps5-opengl`.
- **Press5elect**, for **Crux2** (`pcsx2-ps5`) PS2 child runtime architecture and attribution.
- **[PlayDen](https://github.com/leolobato/playden-ps5)** (`leolobato`) & **[prospero-win](https://github.com/mpereiraesaa/prospero-win)** (`mpereiraesaa`) for external Windows tile bridge compatibility, and **[VI-Patch](https://github.com/ZiZc3/VI-Patch)** (`ZiZc3`, opt-in upstream companion only; never bundled).
- **[ps5-vulkan](https://github.com/mpereiraesaa/ps5-vulkan)** by mpereiraesaa, **[ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus)** by drakmor (which NightMount 2.0 forks under GPL-3.0), **[nsz](https://github.com/nicoboss/nsz)** by nicoboss, **[RomM](https://github.com/rommapp/romm)**, and the open-source **Dolphin**, **libretro**, **ares**, **Azahar**, **melonDS**, **Vita3K**, and **Cemu** communities (full upstream notices and licenses ship in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) with each release).
- **[EglantinePS5](https://github.com/heydemoura/EglantinePS5)** by heydemoura and its contributors, for the Switch 2 player.
- **SwanStation**, **PPSSPP**, **mGBA**, **Mesen** and **Flycast**, for classic systems.
- The **[PlayTendoh](https://github.com/premohq/PlayTendoh)** contributors, whose code is in parts of Nightshade 2: reading Switch 2 game packages, and the PS5 port of the Wii U player.
- **ProsperoTV, ProsperoLight, SwanStationPS5, and ProsperoRadio**, which Physalis, Datura, Mandrake, and Petunia (no public release yet) are based on.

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

Copyright © 2026 BlackBearReloaded. Licensed under GPL-3.0-or-later; see [LICENSE](LICENSE). Third-party components keep their own licenses. Public binaries on GitHub Releases are accompanied by their matching complete Corresponding Source. Insider binaries are delivered with their matching complete Corresponding Source, build instructions and license notices.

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
