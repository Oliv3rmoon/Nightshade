# Roadmap

What is planned for Nightshade, and where each piece stands. Each item, or each part of one, carries a status:

- **Built** - in the code and passing its tests on a computer. Not yet confirmed on a PS5.
- **In progress** - being designed or written now.
- **Planned** - decided, not started.
- **Investigating** - it first has to be found out whether, or how, it can be done.

Nothing on this page counts as working until a tester has run it on a console. Nightshade runs Switch games today. Switch 2 support is in experimental test builds, and no Switch 2 game has run on a PS5 yet (see the [README](../README.md)). Every other system on this page is in development or planned.

## Nightshade 2: one library for every system

### System catalog

The system picker shows all 34 roadmap entries with their current status. Each
system has its own game folder. Planned systems can list files and cover art
while their engines are being integrated.

| Status | Systems |
| --- | --- |
| Runs on PS5 | Nintendo Switch |
| In development | Nintendo Switch 2, Nintendo 3DS, Nintendo DS, NES, Famicom Disk System, VS. System, SNES, Satellaview, Nintendo 64, PSP, Game Boy, Game Boy Color, Game Boy Advance, Super Game Boy, Virtual Boy, Pokémon Mini, Game & Watch, PlayStation, Genesis / Mega Drive, Master System, Game Gear, Sega CD / Mega-CD, Sega Saturn, Dreamcast, PC Engine / TurboGrafx-16, Neo Geo AES, PlayStation Vita |
| Planned | Wii U, GameCube, Wii, iQue Player, PlayStation 2, PlayStation 3 |

### Library and launcher

- **Navigation that does what the thumb did** - one push of the stick is one step, even when the stick rests right at the edge of a press, and a held direction repeats on a fixed beat that a slow frame cannot rush or drag. The D-pad and L1/R1 keep the same beat. *Built.*
- **Menu sounds that keep up** - moving fast restarts a tick with a short fade instead of stacking copies of it, a sound that has to make room for another fades out instead of clicking, and a sound asked for twice in one frame plays once. *Built.*
- **Smoother motion** - movement with its own weight for each kind of element, timed to the display's refresh so it does not judder. Reduce motion will turn all of it down. *Planned.*
- **Automatic cover art** - opt in with an [HTTPS cover provider](COVER_ART.md#artwork-from-an-https-provider). Nightshade checks Switch title IDs or the SHA-256 of supported single-file media, fetches artwork while browsing, and keeps manual and local artwork first. *Built and host-tested. Provider setup and console verification are pending.*
- **Browser transfer** - pair with the launcher's QR screen, select a game file and resume from the last saved byte after a connection drop. Nightshade checks SHA-256 before publishing the game in the selected library folder. The paired HTTPS page also offers recent gameplay screenshots for the active profile and the Nightshade run stage log. *Host-tested. PS5 runtime and browser transfers for keys and saves are pending.*
- **Game cases in 3D** - the focused Nightshade Home shelf cover and game details show the current artwork in perspective with a visible spine. Reduce motion and high contrast use flat artwork. *Built and host-tested.*
- **Collections** - create named groups across consoles from the Library. Add or remove games in their quick settings or game details. Collections are saved per player profile. *Built and host-tested.*
- **Continue** - a cross-system wall of up to eight recent games with available play time and classic save-on-exit status. Software-rendered classics and locally installed Switch games can show a profile-scoped gameplay thumbnail after a clean exit. Supported classics also offer verified frame resume after Save and return, with an explicit Play choice. Switch thumbnail integration awaits a physical PS5 check. *Built and host-tested for classics.*
- **Other launchers** - a different launcher can be installed as a pack, with the built-in one always kept as the way back. *Built, and in releases as an experimental feature since v1.003.* A ready-made alternative front end offered as a download from inside the app, checked against a published checksum and resumable if the connection drops. *Investigating.*
- **Signed releases and rollback** - a build configured with the publisher key verifies the Ed25519 signature on the release checksums before offering a stable update or test build. The local rollback code verifies both signed revisions and their files before offering or restoring the previous version. The recovery tests passed with interrupted changes and preserved unrelated player data. Production signing, the in-app rollback control, and console testing are pending.
- **Controls shown on the controller** - button mapping for every system drawn on a DualSense of Nightshade's own, in the theme's colours. *Planned.*
- **Local multiplayer for classic cores** - signed-in controllers use separate ports, up to the limit of each core. Player one controls the menus and the active profile owns the saves. Host tests covered separate inputs, rumble and reconnects. Physical PS5 controller verification is pending. *In progress.*
- **System icons** - in the library, systems are named in plain text today. A set of simple hardware outlines is being considered; no console maker's logo will be used. *Investigating.*
- **Every line in your language** - a release build stops when a launcher line is untranslated. *Built.* New screens, the in-game menu included, translated before they ship, and a check that stops a build that mixes spellings. *Planned.*

### Setup and settings

- **A setup check for every system** - highlight a system in the Library picker and press Square. See whether the engine is included, which game folders are readable, and the key or firmware requirements the build can check. Switch startup checks apply to Switch. *Built and host-tested.*
- **Folders and defaults for every system** - a games-folder setting for every system is planned. Classic Game settings supports defaults per system and player profile, with resettable per-game overrides. Press Triangle within Game settings to open System defaults. The shortcut follows Menu keybinds. *Built and host-tested for classic defaults.*

### Playing

- **One pause menu on every system** - press Touchpad + L1 for game settings and save states on supported classic cores. Descriptions appear below the selected action or setting, with immediate expansion when Reduce motion is enabled. The menu shows whether a game save is pending or has failed and displays Saving during save-and-return. A failed save keeps the game open for a retry. Triangle opens Button mapping for Player 1 in the current game and profile. Saved changes apply when you resume, and Square restores the profile mapping. The shortcuts follow Menu keybinds. *Built and host-tested for the classic systems.* The opt-in Switch OpenGL menu offers Resume and Return to Library in local solo play. Two original Switch fixtures passed the guest and timer pause checks with Eden's null renderer. Mesa rendered both menu choices, and the ordinary PS5 SDK compiled the native integration. Switch Vulkan, in-menu button mapping, and hardware playback checks are pending.
- **Undo a save-state load** - after restoring a state in a classic core, press Square in the pause menu to return to the point immediately before the load. This uses the current menu binding for the secondary action and lasts for the current session. *Built and host-tested.*
- **Classic battery save snapshots** - Nightshade keeps a verified copy before play and another after a successful save on exit. Restore either one from the classic game's settings, or recover the save from before your last restore. Nightshade checks interrupted restores before launch. Copies belong to the game and player profile. *Built and host-tested.*
- **Additional game folders** - use Game folders in the system picker or Settings to scan a directory for one console, review the results, and keep or forget each folder individually. The library refreshes as choices change. *Built and host-tested.*
- **Automatic library refresh** - check registered folders about every 20 seconds while the launcher is idle. Seen Game Boy ZIP and Wii/GameCube disc headers are read again only when their files change. The Switch library reuses successfully read title and cover metadata during the session. *Built and host-tested.*
- **Classic ROM archives** - ZIP and 7z files for GB, GBC, GBA, NES and SNES open through their existing cores. The archive stays in place and the ROM is decoded in memory. One matching ROM per archive. *Built and host-tested.*
- **Core options** - choose defaults per classic system and player profile, then override them for an individual game. Reset a game's options to the system defaults or reset the system to factory values. Changes take effect at the next launch. *Built and host-tested.* Live changes where the core allows them are planned.
- **Achievements** - the optional development build offers RetroAchievements for NES, SNES, Game Boy, Game Boy Color, and Game Boy Advance cartridges. Softcore keeps matching achievement progress with the emulator state. Hardcore disables save states for the session. Sign-in lasts for the game session. The launch, award, and state paths passed host tests with a simulated service. Physical PS5 testing and persistent sign-in are pending. *In progress.*
- **Picture for the classics** - choose Integer under Picture scaling to scale source pixels by a whole number. Fit is the default and is used when a frame is too large for integer scaling. Screen filter offers CRT scanlines and a handheld LCD grid. Set each default per system and player profile, or override it for an individual game. Changes apply at the next launch. *Built and host-tested.*
- **NES HD packs** - the optional FCEUmm core loads Mesen-format PNG graphics at up to 4× from a `.hdpack` folder beside the game. Enable it in Game settings. Original replacement tiles, controller input, and safe fallback to ordinary graphics passed the host tests. Physical PS5 gameplay remains to be verified. *In progress.*
- **Game Boy, Game Boy Color and Game Boy Advance** - a fault that could stop these games at start-up on a PS5 is fixed, and the engine no longer looks for files outside its own folders. *Built.* These systems stay switched off in release builds until a console confirms them, and will be labelled in development once systems carry a status in the app.
- **Super Game Boy** - the optional mGBA core opens compatible Game Boy cartridges with Super Game Boy palettes, borders and independent profile saves. Physical PS5 gameplay remains to be verified. *In progress.*
- **VS. System** - the optional Mesen core opens arcade NES cartridges from the VS. System library, including ZIP and 7z archives. L2 and R2 insert coins in separate slots. Per-game core settings include the cabinet's DIP switches. Physical PS5 gameplay remains to be verified. *In progress.*
- **Satellaview** - the optional Mesen-S core loads slotted cartridges and `.bs` memory packs for offline play. A memory pack needs a user-supplied `BS-X.bin`. The library supports ZIP and 7z and isolates SRAM and flash changes by game and profile. Physical PS5 gameplay remains to be verified. *In progress.*
- **Nintendo 64** - the launcher can opt into the interpreter for native OpenGL development builds. It uses the existing per-game settings and profile saves. Physical PS5 gameplay remains to be verified. *In progress.*
- **Virtual Boy** - the launcher can opt into the software-rendered core for `.vb` and `.vboy` cartridges in native OpenGL development builds. It uses the existing per-game settings and profile saves. Physical PS5 gameplay remains to be verified. *In progress.*
- **Pokémon Mini** - an optional core for `.min` cartridges, with profile-specific EEPROM, per-game settings and FreeBIOS. The opt-in held playback controls passed host tests for fast-forward, slow motion and rewind. Physical PS5 gameplay remains to be verified. *In progress.*
- **Game & Watch** - the optional GW core opens `.mgw` simulator packages, including ZIP and 7z archives, with persistent values stored per game and player profile. Physical PS5 gameplay remains to be verified. *In progress.*
- **Switch 2** - Switch 2 games to be started from the same library through a second runtime, [EglantinePS5](https://github.com/heydemoura/EglantinePS5) by Heyde Moura, with Nightshade's own loading screen and performance overlay. Off by default and labelled in development. A game that fails returns to the library and is never restarted on its own, and no game is listed as running until a console has run it. *In progress.*
- **GameCube, Wii, Wii U and 3DS** - each as its own program that Nightshade starts and returns from, one system at a time. *Planned.*
- **Nintendo 3DS** - the optional Azahar software core opens ordinary `.3dsx` homebrew. The SDK bundle passed its link and import checks, and an original application ran through the macOS session. Physical PS5 gameplay is pending. *In progress.*
- **Wii U homebrew** - the library identifies `.wuhb` bundles and reads their display names. The original Prism Crossing app ran through Nightshade on Linux as RPX and WUHB. Standalone Cemu also loaded the RPX, ran its PowerPC code, drew both TV and GamePad frames, and responded to mapped A press and release. The loader, interpreter and OSScreen passed the PS5 SDK link check. Connecting those guest frames to VideoOut, launch from the library, and console playback remain planned.
- **GameCube and Wii disc discovery** - the Library reads the disc header in supported containers, including GCZ with a compressed first block. Game keys stay tied to the registered folder and file. *Built and host-tested.*
- **GameCube and Wii homebrew** - the Library recognizes standalone `.dol` programs in their matching folders. Both original diagnostics ran through Nightshade on Linux and responded to controller input, including an emulated Wii Remote. Native PS5 playback remains planned.
- **iQue Player** - the Library is available for game discovery. An original homebrew test requires an iQue machine model and a supported launch path that can exercise its controller routing. *Planned.*
- **PlayStation 2** - the Library recognizes PS2 disc images and R5900 homebrew ELFs. The original Harbor Lights diagnostic ran through the macOS host Session with Play!, including OpenGL video and Cross input. Native PS5 playback remains planned.
- **PlayStation** - the optional SwanStation core opens games from the PlayStation library with software rendering, save states and a memory card for each game and profile. Physical PS5 gameplay remains to be verified. *In progress.*
- **PSP** - the optional PPSSPP interpreter opens PSP-1000 homebrew in ELF and plaintext PBP packages from the PSP library and renders in software. The native SDK build linked, and video and input passed on Linux. Physical PS5 gameplay is pending. *In progress.*
- **PlayStation Vita** - the optional Vita3K interpreter opens compatible homebrew VPKs and unpacked application folders from the Vita Library, including builds with regular assets. Ripple Lights passed browser delivery and ran through the Linux Nightshade Session with mapped input, framebuffer changes, close and reopen, and scoped storage. The opt-in core passed the PS5 SDK build and link checks. Console playback remains in development.
- **Master System and Game Gear** - the optional Gearsystem core opens cartridges and single-game archives from their own libraries. It uses Nightshade's save states, per-profile battery saves and standard controller mapping. Physical PS5 gameplay remains to be verified. *In progress.*
- **Genesis / Mega Drive and Sega CD / Mega-CD** - the optional BlastEm interpreter opens cartridges, single-cartridge archives, and compatible CUE and CHD disc images from their own libraries. It supports two controllers, per-profile game saves and save states. A Sega CD disc requires a BIOS for its region. Physical PS5 gameplay remains to be verified. *In progress.*
- **Sega Saturn** - the optional Beetle Saturn interpreter opens compatible CUE and CHD discs. It uses player-supplied regional firmware, software video, two controllers, save states and internal backup RAM for each game and profile. Physical PS5 gameplay remains to be verified. *In progress.*
- **Dreamcast** - the optional Flycast interpreter starts compatible homebrew ELF files with emulated firmware, OpenGL video, two controllers, and save states. Disc images, VMU saves and physical PS5 verification are pending. *In progress.*
- **PC Engine / TurboGrafx-16** - the optional Beetle PCE core opens HuCards, SuperGrafx cartridges and PC Engine CD images. The library checks firmware for CD games, and saves stay with the game and profile. Physical PS5 gameplay remains to be verified. *In progress.*
- **Neo Geo AES** - the optional Geolith core opens `.neo` cartridges and single-cartridge ZIP and 7z archives. It uses player-supplied AES firmware, two controllers, save states and a memory card for each game and profile. Physical PS5 gameplay remains to be verified. *In progress.*
- **PlayStation 3** - the shared Library identifies PS3 PPU ELF homebrew. The [macOS host runner](PS3_HOMEBREW.md) opens the original fixtures by Library key in stock RPCS3 and refreshes the Library on return. The console runtime and audio verification remain planned.

### Trust

- **Compatibility reports** - an optional report when a supported game ends. **Not now** is selected first. Review the release, system, core, game content identifier, and selected outcome. Export the JSON locally or send it to a configured HTTPS log. [The log service](../tools/compatibility-log/README.md) shows aggregate results in a browser and counts a retried submission once. *Built and host-tested. A public deployment and PS5 verification are pending.*
- **Builds that check themselves** - a package is refused when its program image is more than twice the size of the largest Nightshade build known to have run on a console (a cautious limit, not a measured PS5 one) or when its files are incomplete, and an engine is refused at build time when it was linked in a way that would break it silently. *Built.*
- **A status on every system** - the system picker and game details show whether the system runs on PS5, is in development or is planned. *Built.*

## Switch

These items carry over from the earlier roadmap and have not been given a status yet.

- **FPKG support** - install Nightshade as a fake package, alongside the current homebrew folder install.
- **More performance** - CPU and GPU work to keep demanding games at their target frame rate: the short stutter when a game reaches new areas (the block list, **Compile ahead** in **Settings > Performance**, once it has run in more games and can be on by default), heavy cutscenes, and games that run slower in Docked mode than in Handheld.
- **More reliable game loading** - a game that hangs while it loads can now be left with Touchpad + L1; the hangs themselves still need a log from a game that does it.
- **Game names in the menu's language** - a game carries a name for each language; the Library shows the first one that is text. Show the one in the menu's language, and the name from an installed update when it has one.
- **Real Joy-Cons and Pro Controllers (investigation)** - play with the original controllers connected to the PS5. The PS5 does not pair them itself, so this first needs to find out whether a homebrew app can read them: a wired Pro Controller over USB looks more likely than Joy-Cons, which only connect over Bluetooth.
- **Keyboard as a controller** - map a USB keyboard's keys to the game's buttons, like the DualSense's. Text entry itself is done: it uses the PS5's on-screen keyboard.
- **Multiplayer with Eden on other systems (investigation)** - join Eden's multiplayer rooms from the PS5 and play with Eden players on PC, Linux and Android, entering a room's address by hand, including a room hosted on your local network (no PSN needed). Rooms only accept the same Eden version on every side, so each release would name the matching PC version.
- **DualShock 4 controllers** - use DualShock 4 controllers as players too, next to the DualSense, so multiplayer games do not need four DualSense controllers.
- **Controller type for each player** - choose, for each of the four connected controllers, which controller the game sees: a Pro Controller, a pair of Joy-Cons, a single left or right Joy-Con, a GameCube controller, or Handheld mode, as Eden does on other systems.
- **Better OpenGL performance** - make the OpenGL renderer faster, and add tuning options for it.
- **More game compatibility** - validate more games on the PS5, and fix what keeps them from running well, such as games that crash at launch.
