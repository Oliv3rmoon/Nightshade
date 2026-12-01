# Settings

The settings that take more than a line to explain: the Performance switches and speed limit, frame generation, profiles, settings per game, the switches for testing a game that stops the GPU, button mapping, language, accessibility and update notices.

## Performance settings

**Settings > Performance** trades accuracy for speed, for every game. A change applies when a game starts.

| Setting | In the file | Default | What it does |
|---|---|---|---|
| Compile ahead | `block_list` | off | The code a 64-bit game compiled in earlier sessions is compiled again on a spare CPU as it starts, so the game stutters less when it reaches that code. In the one large game it was measured in, the game loaded sooner and its first seconds of play held their frame rate, while the emulated processor worked about a tenth harder afterwards. It has run in one game on the console so far; switch it off if a game misbehaves. |
| Asynchronous shaders | `async_shaders` | off (on for Tears of the Kingdom) | A new effect is drawn once its shader is ready instead of pausing the game for it. Things can be missing for a moment. With the Vulkan renderer only: the OpenGL renderer ignores it. See [Asynchronous shaders](#asynchronous-shaders). |
| Faster GPU emulation | `fast_gpu` | off | The emulator's lowest GPU accuracy. Faster in demanding games; graphics can be wrong. |
| Faster CPU emulation | `unsafe_cpu` | off | Less exact floating-point math. A few games misbehave. |
| Faster DMA | `unsafe_dma` | off | Less exact memory transfers to the GPU. A few games show wrong graphics. |
| Reactive flushing | `reactive_flushing` | on | Keeps what a game reads back from the GPU exact. Off is faster; some effects break. |
| Skip CPU invalidation | `skip_invalidation` | off | Skips some checks when a game changes memory the GPU uses. Textures can be stale. |
| Compact memory | `compact_memory` | off | Gives back memory a game wrote but left mostly empty, 16 KiB at a time instead of 2 MiB (see [Memory](#memory)). More free memory; a game that writes there again waits about 0.3 ms for it, so a game that keeps rewriting such memory can stutter. Measured: 100 to 300 MiB more free in two games, at the same frame rate. |

A game can have its own values: in its settings, **Performance** (see [Settings per game](#settings-per-game)). In the settings file, `"performance"` at the top level is what the switches set, and one inside a game's entry under `"games"` is that game's, whose values go first:

```json
{
  "performance": { "block_list": false, "async_shaders": false, "fast_gpu": false, "unsafe_cpu": false,
                   "unsafe_dma": false, "reactive_flushing": true, "skip_invalidation": false,
                   "compact_memory": false },
  "games": { "0100000000010000": { "performance": { "fast_gpu": true } } }
}
```

### Asynchronous shaders

With **Asynchronous shaders** off, a draw whose pipeline is not built yet waits for it, and so does the frame. With them on, the draw is left out until the pipeline is ready, except where leaving it out would show for longer than a frame. Such a draw waits:

- when it draws into a target smaller than 640x360 (lookup tables, noise or fog textures a game makes once and keeps: left out, they would be missing for the rest of the session; the rule of [Eden PR #4639](https://git.eden-emu.dev/eden-emu/eden/pulls/4639));
- when it has 6 indices or vertices or fewer and does not use depth (a full-screen pass).

A draw that uses depth is left out even when it is small (upstream Eden's rule): the scene draws it again next frame.

**Tears of the Kingdom has them on** unless its own Performance settings (Library > Game settings > Performance) have the switch: there it builds hundreds of new pipelines for minutes after a save loads and wherever new scenery streams in, and with the switch off each one holds the frame. Its own switch, on or off, always decides; **Settings > Performance** does not, because saving that page writes the switch for every game. A safe start ([Safe Launch](#safe-launch)) turns them off. The launch report says `Asynchronous shaders on: this game's own default` when the default decided, and the `Performance:` line says `async shaders on` or `off`.

Every 5 s while a game plays, `stderr.log` gets a line with what the session did so far with draws that found their pipeline unbuilt, when that changed: each draw counts every time it is drawn before its pipeline is ready. For example:

```
EDEN_ASYNC_SHADERS on=1 skipped=812 skipped_depth=2304 waited_small_target=96 waited_small_draw=40 waited_sync=0
```

`skipped` and `skipped_depth` were left out, `waited_small_target` and `waited_small_draw` waited for the rules above, and `waited_sync` waited because the switch was off.

### A timing run

With an empty file named `cost-run.txt` in the app's folder (where it is installed, usually `/data/homebrew/PPSA99008`), the Vulkan renderer times where its work goes, in any build. The launch report says `Timing run: cost-run.txt is in the app's folder`, and every 5 s `heap.log` (beside `stderr.log` in `/data/prosperoeden/logs`) gets one `EDEN_VULKAN_COST api=<name> calls=<n> ns=<n>` line for each of the renderer's timers, with the session's totals so far: the time between two lines is the difference. The ones about new pipelines:

| `api=` | What it times |
|---|---|
| `graphics_pipeline` | the driver building a pipeline, on the builder threads (the shader cache's at the start too) |
| `shader_prepare` | the GPU thread making a new pipeline: Eden's translation of the game's shaders and the rest |
| `shader_ir`, `shader_spirv` | that translation's two parts |
| `pipeline_ready_wait` | draws waiting for a pipeline still being built (asynchronous shaders off, or a rule above) |

The timers cost a little on every draw: take the file out after the test. Send `heap.log` and `stderr.log` with the session's `.prev.log` copies.

### The GPU stall timeout

Belladonna gives the GPU up as lost when it makes no progress for 10 seconds: Nightshade closes with a crash report that names `VK_ERROR_DEVICE_LOST`, and `stderr.log` has the stall report (`radv/ps5 stall:`). The driver cannot tell one very long piece of GPU work from a hang. If a game closes this way at a point where it is known to work hard (a long loading screen, the first start after an update), a file named `gpu-stall-timeout.txt` in the app's folder (usually `/data/homebrew/PPSA99008`) holding a whole number of seconds, such as `30`, gives the GPU that long instead, in any build. Values below 2 count as 2 and values above 120 as 120. The launch report says `GPU stall timeout: 30 s (gpu-stall-timeout.txt is in the app's folder)`, or that the file was not a number and 10 s still applies. The value is read once per start of the app.

A longer timeout means a GPU that has really stopped takes that much longer to close. If a game still closes with the file in place, send the logs: a stall that outlasts 30 s or more is a hang, not slow work. Take the file out when you no longer need it.

### The shader cache while the game plays

A game's start builds the pipelines it saved in earlier sessions (its shader cache): Tears of the Kingdom has about 16,000, which took 200 seconds at every start. With the Vulkan renderer the game now starts as soon as its graphics are ready, and the cache is read and built while it plays, on the spare CPUs. Until a pipeline is built, the game builds it itself when it needs it, as it does any new one: with **Asynchronous shaders** on, what uses it is missing for a moment; with them off, the game pauses for it. `stderr.log` says `Shader cache: the game starts now` at the start, how far the build is every 5 seconds, and `Shader cache ready: ... built while the game ran` at the end.

It is in the settings file only, on unless switched off there, for every game or one: `"background_shader_cache": false` in `"performance"` (or in the game's own) builds the whole cache before the game starts, as before. Leaving the game while it loads stops that build too. The launch report says `shader cache while playing on` or `off`. The OpenGL renderer always builds it before the game starts.

```json
{ "games": { "<the game's title ID>": { "performance": { "background_shader_cache": false } } } }
```

The accuracy switches help only where a game is held back by what they relax. In the scene they were measured in on the console, a large game standing at its frame rate limit, switching all of them on changed neither the frame rate nor how busy the emulated processor and the graphics thread were. Leave them off unless a game runs under its frame rate, and switch them back off if its graphics go wrong.

Resolution, the upscaling filter, the renderer and the refresh rate, which change speed too, are in **Settings > Video** and in a game's own settings.

### Idle emulated cores

An emulated CPU core with no runnable guest thread waits for an interrupt to wake it. Waking a
sleeping core takes the console's scheduler some time, so a core first watches for the interrupt
for a short while (up to 0.5 ms) before it sleeps. Each core sets how long from its own recent
waits. A core that is handed work within that time keeps watching and wakes at once, as before.
A core whose waits keep running past it (a few dozen in a row, about a frame or two) stops
watching and sleeps at once, leaving that CPU time to the rest of the console. The first short
wait after that sleeps; the core then watches again as long as before.

The CPU overlay's numbers are the emulated cores' work: the time a core spends watching for an
interrupt while it waits (above) is waiting, and is not counted. A game that waits very often for
very short times keeps its core watching nearly all the time; Kirby and the Forgotten Land's main
core read 95-97% that way while it did about 60% work. With **CPU by core** off, the CPU overlay
shows the busiest emulated core, rather than total PS5 CPU usage. A core executing guest or
emulator work can still reach 100%.

### Speed limit

**Settings > Performance > Speed limit** is how fast a game may run, as a percentage of the console it was made for (Eden's *Limit Speed Percentage*). Left and right move over **100%** (the default, and what every earlier version did), **150%**, **200%**, **300%** and **Unlimited**. A game can have its own in **Library > Game settings > Performance**, which follows Settings until you choose one; it applies when a game starts.

Above 100%, the emulated console's display refreshes that much more often, so a game that waits for it runs faster when the PS5 has the time to spare. A game locked to 30 FPS can then reach 60 at 200%, without a 60 FPS mod. It speeds up the whole game, not only its frame rate: a game that keeps time by counting its frames (many do) also plays faster, its animations, timers, music cues and physics included, while a game that keeps time by the clock shows more frames at the same pace. Where the console cannot keep up, the game runs as fast as it can and no faster. **Unlimited** switches the limit off: the game runs as fast as the console allows.

| In the menu | In the file |
|---|---|
| 100% | `"100"` (the default) |
| 150% | `"150"` |
| 200% | `"200"` |
| 300% | `"300"` |
| Unlimited | `"unlimited"` |

```json
{
  "performance": { "speed_limit": "100" },
  "games": { "0100000000010000": { "performance": { "speed_limit": "200" } } }
}
```

The launch line says what a session got (`Performance: ... speed limit 200%` in `stderr.log`).

### Adaptive guest clock

Games use the normal guest tick rate by default. The automatic clock adjustment introduced in
v1.001.000 can feed back on itself: if a game waits on its tick counter to pace a frame, slowing
that counter lengthens the wait, which the adjustment mistakes for more work. A 30 FPS game can
then settle at 25.5 FPS even after a brief delay.

For a game that drops its frame rate in steps (for example, from 30 to 20 FPS), the old workaround
remains available as an advanced option in `config/prosperoeden.json`, under that game's title ID:

```json
{
  "games": { "0100000000010000": { "adaptive_clock": true } }
}
```

This is a file-only option; there is no menu switch. Leave the game before editing the file, and
start it again afterwards. It reduces the guest's tick rate by at most 15%; audio and kernel
timeouts keep their normal clocks. Remove the option or set it to `false` if play slows down.
The launch log records `adaptive clock on` or `adaptive clock off` for each session.

### Console memory

A game's console has 4 GiB of memory, and its kernel divides them between the game, the applets and the system. **Settings > Performance > Memory** gives games the larger memory the console's developer units have: how much the game and everything running in it is told there is. Left and right move over the three; it applies when a game starts, so leave the game and start it again.

| In the menu | In the file | The game is told | |
|---|---|---|---|
| 4 GiB | `4Gb` (the default) | 4 GiB | The memory a game's console has. Everything works with it. |
| 6 GiB | `6Gb` | 6 GiB | |
| 8 GiB | `8Gb` | 8 GiB | |

A game can have a memory of its own: **Memory** in its own Performance settings (Triangle in the Library), after the speed limit. A mod that keeps memory of its own asks the kernel how much there is and takes what it wants from the answer. A mod that wants more than 4 GiB then finds less than it asked for, and the game stops before its first picture; that mod's game needs 6 or 8 GiB, as [Mods](MODS.md) describes.

**Tears of the Kingdom plays with 4 GiB unless a mod is switched on for it.** Told it has 8 GiB, it is handed 6.4 GiB (twice what a Switch gives it) and fills it: on a tester's console every session with 8 GiB and no mods ended 19 to 74 minutes in, after the game suddenly wrote gigabytes of memory it had never used. With one of its mods on, the layout chosen applies, since the mod may need it. The launch line says when this happens (`Memory layout: 4Gb (4 GiB), not the 8Gb chosen`).

```json
{
  "performance": { "memory_layout": "6Gb" },
  "games": { "0100000000010000": { "performance": { "memory_layout": "8Gb" } } }
}
```

The menu is `"performance" / "memory_layout"` in the settings file, so the two are the same thing and either can be changed with the other. A game can still be given one of its own in the file, inside its entry under `"games"`, which comes first: the menu's value is for every game. Above 4 GiB the guest's memory is backed where the game's kernel uses it, so a 6 GiB layout holds only what a session touches; the memory pool the processor shares with the graphics still has to take that much, so a demanding game at a high resolution can go from running out of graphics memory to running out of the pool. Give the larger memory to the game that needs it rather than to every game. A line at launch says which one a game got (`Memory layout:` in `stderr.log`).

## Memory

A game's console has 4 GiB of memory (or the larger layout chosen under **Memory**), and a game is
handed most of it. ProsperoEden takes the console's memory for it only where the game writes: a part
that was never written, or that the game's console cleared or freed whole, reads as zeroes from one
shared block and takes nothing, and a part that holds only zeroes again is given back now and then.
A 64-bit game holds 600 MiB to 2 GiB less of the console's memory this way, measured at the same
frame rate; a 32-bit game keeps the whole block. **Compact memory** does the same in 16 KiB pieces
inside memory the game wrote.

The launch log says it (`EDEN_CRAM on` in `stderr.log`, and every 30 s what is held), and
development builds can switch it off with `cram=off` in `dev-settings.txt`.

## Post-processing

**Settings > Video > Post-processing** draws a look over the game's picture: one of Eden's presets of ReShade FX effects, or off (the default). Each game can have its own in **Library > Game settings > Video**, as the other video settings.

Six presets come with the app:

| Preset | What it does |
|---|---|
| Anime | Cleans the picture, then flat bands of light with inked edges and a small glow |
| Cinematic | Soft glow on highlights, a filmic contrast curve, cool shadows and warm highlights, fine grain, a gentle vignette |
| Clean | Removes dithering and compression noise, smooths banded skies, brings edge detail back; a safe start |
| Dreamy | Soft focus: the centre stays sharp while the rest blurs, with a wide glow over highlights |
| Retro | An old television: colour fringing at the edges, curved scanlines with a phosphor mask, darker corners |
| Vivid | Warmer, more saturated colour, deeper blacks and brighter whites, a light sharpen |

The presets are files in `/data/prosperoeden/user/post_presets` (`.fxp`; the app writes the six there the first time), built from the effects in `/data/prosperoeden/user/post_shaders` (`.fx`).

| Folder | What goes in it |
|---|---|
| `/data/prosperoeden/user/post_presets/` | Presets (`.fxp`): a name, a description and the chain of effects |
| `/data/prosperoeden/user/post_shaders/` | ReShade FX effects (`.fx`) and the files they include (`.fxh`) |
| `roms/<game>/reshade/` | One game's own presets and effects, in its game folder (see [Game files folder](INSTALL.md#game-files-folder)) |

A game's own `reshade/` folder works like both folders at once: its presets (`.fxp`) are offered in that game's settings only, listed first, and the effects it holds (`.fx`, `.fxh`, and textures in `Textures/`) are used for that game, before an effect of the same name in `post_shaders/`. So a game folder can carry a preset made for it together with the effects it needs.

Restart ProsperoEden after adding files: the list is read when the menu opens. A ReShade `.ini` preset does not load as it is; write its effects into a `.fxp` chain instead (below). A preset file of your own in that folder is listed beside them by its name: its `chain=` line names the effects in order, each with its technique and values (`Bloom.fx|Bloom|Radius=1.2,Amount=0.25;Sharpen.fx|Sharpen|Amount=0.75`). An effect it names that the console does not have is left out.

- It is drawn by the **Vulkan** renderer; with OpenGL the game shows as it is.
- It applies when a game starts. A line at launch (`Post-processing:` in `stderr.log`) names the preset, or says why it is off.
- Each effect costs GPU time every frame, more at higher resolutions and at 4K output. A game that is already at its limit can lose frame rate.

## Frame generation

Frame generation shows, between two pictures a game draws, one that is made up from them. A game that runs at 30 FPS then looks like 60. It does not make the game itself faster, it adds a little delay between a button and its effect, and fast motion can show faults in the made-up pictures. It works with the Vulkan renderer.

**Frame gen method** chooses how the pictures are made: **MihawkGen**, a neural network that comes with the app and needs nothing else, or Lossless Scaling. A method that is not available on the console is skipped.

Lossless Scaling's frame generation ([Lossless Scaling](https://store.steampowered.com/app/993090/Lossless_Scaling/)) cannot be included with ProsperoEden: for it you need your own copy of that program.

1. On the PC where Lossless Scaling is installed, find `Lossless.dll` in its folder (with Steam: `steamapps/common/Lossless Scaling`).
2. Copy it to the console as `/data/prosperoeden/user/lossless/Lossless.dll`.
3. Set **Frame generation** to on in **Settings > Video**, or for one game: Triangle on the game in the Library, then **Video**. It applies the next time the game starts.

Without the file, the three settings are greyed out and say **Unavailable**.

| Setting | What it does |
|---|---|
| Frame generation | On or off |
| Frame gen target | The rate to reach: as many pictures are added as it takes. **60 Hz** suits a 30 FPS game on the usual output; more than 60 needs **Refresh rate** at 120 Hz and a display that shows it. **Auto** leaves it to the multiplier |
| Frame gen multiplier | With the target on Auto: 2x, 3x or 4x the game's own pictures |

A game that already fills the output, such as one at 60 FPS on the 60 Hz output, gains nothing from it. When it does not run, the log of the session says why, in the lines that start with `framegen:`.

## The performance overlay

The FPS overlay (Touchpad + R1 while playing, **FPS overlay** in **Settings > Video** or a game's own Video) is one line over the game: `VLK 1920x1080 30FPS 33.3/41.2MS CPU 55% 40% 12% GPU 43% MEM 4.1/8.0G LOW GFX 2.5G HEAP 1.1/1.5G SHD 45%`. **Settings > Video > Overlay options** turns each piece on or off:

| Piece | What it says |
|---|---|
| Backend, Resolution | The renderer (`VLK`, `OGL`) and the size the game renders at |
| FPS | The game's frames a second; with frame generation, the game's and the output's (`30/60FPS`) |
| Frame time | The worst frame of the last second, in milliseconds |
| Average frame time | Before the worst, the last second's average frame (`33.3/41.2MS`): a worst far above the average is a stutter, both high together a slow scene |
| Speed | How far the game runs behind full speed, when it does |
| CPU, CPU by core | The emulated cores' work, each or only the busiest |
| GPU | How busy the GPU is |
| Memory | What is taken of the memory pool the CPU and the GPU share, of all of it, and the graphics' part (`GFX`) |
| Memory pressure | `LOW` after the pool while it is short (the caches are giving memory back), and Nightshade's own memory (its heap): in use of what it holds of the pool (`HEAP 1.1/1.5G`, the `heap_used` and `heap` of the `EDEN_MEMORY` lines in `heap.log`) |
| Shader cache progress | While the game's saved shaders are built as it plays ([The shader cache while the game plays](#the-shader-cache-while-the-game-plays)), how far that is (`SHD 45%`); gone once they are built |
| Ping | The round trip to a multiplayer room's server |

Average frame time, memory pressure and shader cache progress are on for a new install. Settings saved by an earlier version keep the pieces they had: turn them on in Overlay options.

## System setup

Open the Library's system picker, highlight a system, and press **Square**
to open **System setup**. The screen shows the engine's availability and the
configured game folders, with a status for each folder. It also shows the
firmware or keys that the selected engine needs. Switch uses its startup
validation, so reopen Nightshade after replacing its keys or firmware.

The check is read-only and works before adding a game. Use **Circle** to
return to the same place in the picker.

## Profiles

**Settings > Profiles** lists the people who play on this console, up to eight. Each profile keeps its own save data, its own settings (everything under Settings, and each game's own settings) and its own Continue Playing and Recently Played. The game files folder is the console's and is the same for everyone.

- **Cross** plays as the highlighted profile. The home screen names who is playing once there is more than one profile.
- **New profile** adds one. It starts with the settings of the profile that made it, and with no save data.
- **Left and right** change a profile's name: the names of the PS5 users signed in, then "Player 1" to "Player 8".
- **Square**, pressed twice, takes a profile off the list. Its save data stays on the console.

Each profile can keep its save data on a server of its own; see [Save sync](SAVES.md#save-sync).

The menu opens with the profile that the PS5 user in front chose last. If you used an earlier version, your saves, settings and recently played games are the first profile's, where they always were.

## Settings per game

**Settings** holds what every game uses. A game can differ from it: in the Library, press Triangle on the game (or choose **Game settings** on the home screen, for the game you played last). Its settings are a page that lists **Video**, **Performance**, **Audio**, **Controls**, **System** and **Language**, and each one says how many of its settings the game changes. Inside, a setting shows **Default** with the value Settings has until you choose another one for this game; going past the last choice comes back to **Default**. A change applies the next time the game starts.

| Kind | What a game can have of its own |
|---|---|
| Video | Video profile ([Video profiles](#video-profiles)), renderer, resolution, upscaling filter, ASTC textures, refresh rate, FPS overlay, frame generation with its target and multiplier |
| Performance | Each of the switches, the speed limit, and the game's console memory ([Console memory](#console-memory)) |
| Audio | Game volume, mute |
| Controls | Vibration, and a button mapping of its own |
| System | RNG seed: with a seed the game is loaded at the same place in memory at every start, which some mods need. Left and right switch between **Random** and the seed; Cross opens the keyboard to type another one. The game's own random numbers still change from start to start |
| Language | The language the game is given |

The output resolution, the menu's sounds and the accessibility settings are the same for every game.

**Quick settings.** Options on a game (in the Library, on the home screen, or on its settings page) opens a panel with **Play**, **Start in safe mode** ([Safe Launch](#safe-launch)), and the settings players change most: the video profile, resolution, upscaling filter, renderer, FPS overlay and frame generation. Each change is saved for that game at once, as on its settings page; Triangle opens that page for everything else. With the Nightshade theme its **Favorite** row puts the game under **Favorites** in the Library; the favorites are kept in `config/favorites.json` (`{"games": [the games' file names]}`).

**Collections.** In the Nightshade Library, open **Collections** in the toolbar to browse a named group or choose **New collection**. To add or remove a game, press **Options** on its tile and choose **Collections** from Quick settings or its game details. You can put games from different consoles in the same group. Collections belong to the active player profile. Games on a disconnected drive appear again when the drive comes back.

**PlayStation Vita.** In the Library system picker, choose **PS Vita** to view or add game folders. The default folder is `systems/psvita/games` under Nightshade’s data folder. The library recognizes standard homebrew `.vpk` packages and unpacked title folders with `eboot.bin` and `sce_sys/param.sfo`. Scanning reads the title metadata and leaves the files in place. System setup lists Vita as **In development** and its emulator as **Unavailable** on PS5. Original Vita homebrew has passed the Linux Session test.

**Continue.** Press **L1** from Home in the Nightshade layout to see recent games across systems. A card shows play time from completed sessions while the game remains in your profile's recent list. Software-rendered classic games also keep a gameplay thumbnail in the active profile when you use Save and return. Cards use game cover art when a thumbnail is unavailable. Use **Cross** for **Play** to start from the game’s normal save. On supported classic games, **Square** selects **Resume saved frame** after a successful **Save and return**. The saved frame belongs to this game and profile. If the game, core, emulation settings or save has changed, you can choose **Play**. Frame resume is unavailable in Hardcore mode. These buttons follow **Menu keybinds**. A game on a disconnected drive returns to the wall when the drive is available again.

One more is in the settings file only, for a game whose graphics break with it: `"vertex_input_dynamic": false` in the game's entry under `"games"` makes the Vulkan renderer build each pipeline's vertex input into the pipeline instead of setting it while drawing (`VK_EXT_vertex_input_dynamic_state` off). On desktop RADV, Pokémon Legends: Z-A draws flashing colour after the train station with it on, and players fixed it this way ([#59](https://github.com/Swordpdf/ProsperoEden/issues/59), [#112](https://github.com/Swordpdf/ProsperoEden/issues/112)). A game with it off builds more pipelines, so it can stutter more the first time it draws something. The launch report says `dynamic vertex input on` or `off`. Changing the game's settings in the Library keeps it; take it out of the file to switch it back on.

```json
{ "games": { "<the game's title ID>": { "vertex_input_dynamic": false } } }
```

### Classic system defaults

Open a classic game's **Game settings** from the Library or its pause menu. Press **Triangle** to open **System defaults**, where Left and Right change the selected core option, **Picture scaling**, or **Screen filter**. Triangle follows your **Menu keybinds**. Choose **CRT scanlines** for horizontal lines, **LCD grid** for a handheld pixel pattern, or **Off** for the original picture. Changes apply at the next launch.

A game's own choices take precedence over the current player's system defaults. When neither scope has a choice, Nightshade uses the factory value. The game settings screen marks inherited values as **System default**. **Reset game settings to system defaults** clears the game's core and picture overrides. **Reset system defaults to factory values** clears the player's defaults for that system. Button mapping has its own reset.

For Nintendo DS, open the **Audio** category to choose **Sound interpolation** before launch. None matches the original DS audio. Linear, Cosine, Cubic, and Gaussian smooth the sound between samples.

### Held playback controls for classic games

For NES, Famicom Disk System, Super Nintendo, Game Boy, Game Boy Color, Game Boy Advance, Pokémon Mini, Master System, Game Gear, and Genesis / Mega Drive, open **Game settings** and turn **Held playback controls** on for the next launch. The factory setting is Off. Choose it in **System defaults** to apply it to that system on the current player profile.

| Hold during play | Action |
| --- | --- |
| Touchpad + R2 | Fast-forward at 2× speed |
| Touchpad + L2 | Play at half speed |
| Touchpad + D-pad Left | Rewind through recent frames |

Release either button to return to normal speed and audio. Rewind history stays in memory for the current session, and loading a save state starts a new history. Game Boy, Game Boy Color, Game Boy Advance, and Genesis / Mega Drive keep the current cartridge battery data when rewinding, just as they do when loading a state. Pokémon Mini restores the earlier EEPROM contents in memory and writes the restored data on a subsequent save. RetroAchievements Hardcore allows fast-forward and disables slow motion and rewind. **Touchpad + L1** still pauses.

### Classic achievements

In a development build with RetroAchievements enabled, open **Game settings** for an NES, SNES, Game Boy, Game Boy Color, or Game Boy Advance game and press **R3**. Choose **Softcore** or **Hardcore**, then select **Sign in and start**. The PS5 hides the password while you type. This sends your sign-in, cartridge hash, and achievement activity to RetroAchievements. Your sign-in lasts for this game session.

Softcore save states carry matching achievement progress for the current account, game, and Nightshade profile. Hardcore keeps the game's own saves available and disables save states for the session. The service requires [client approval](https://github.com/RetroAchievements/rcheevos/wiki/rc_client-integration#user-agent-header) to recognize Hardcore awards from a new build.

## Video profiles

A video profile sets several of the Video and Performance settings at once: **Settings > Video > Video profile** for every game, and **Video profile** in a game's own Video (or its Quick settings) for one game.

| Profile | Resolution | Upscaling filter | ASTC textures | Faster GPU emulation | Asynchronous shaders |
|---|---|---|---|---|---|
| Minimum | 0.75x | AMD FSR | Compressed | On | On |
| Recommended | 1x | Bilinear | Compressed | Off | Off |
| High | 1.5x | Bicubic | Compressed | Off | Off |
| Ultra | 2x | Bicubic | Compressed | Off | Off |

Every profile also turns frame generation and post-processing off. Recommended is what a new install has. ASTC textures stay compressed in all of them: held decoded they take four times the graphics memory, and above 1x that is what a game runs out of.

A profile is not saved as such: choosing one writes those settings, and the menu reads back which profile they match. Change one of them by hand (or turn frame generation on) and the profile shows **Custom**; choose a profile again to set them all back. Settings saved before profiles existed are not changed: they show as the profile they match, or Custom. In a game's own settings, **Default** keeps Settings' values (and shows Settings' profile), and choosing a profile gives the game those values of its own; going back to **Default** takes back only what a profile sets.

Some games have profiles of their own. **Tears of the Kingdom** keeps the console's 4 GiB, compressed ASTC textures and asynchronous shaders in every one (see [Console memory](#console-memory) and [Asynchronous shaders](#asynchronous-shaders)): its profiles set the game's own memory to 4 GiB, so with a mod that needs more, set its **Memory** by hand afterwards (the profile then shows Custom).

## Safe Launch

**Start in safe mode** (in a game's [Quick settings](#settings-per-game), or **Options** under the home screen's message when a game could not start) starts the game once with settings that start nearly anything, and with its mods and cheats off:

- 1x, Bilinear, ASTC textures compressed, a 1080p output at 60 Hz, no frame generation and no post-processing;
- every Performance switch at its default, the console's 4 GiB of memory, a speed limit of 100%;
- no mods and no cheats.

A regular safe start keeps the renderer, console mode, controls, language, audio,
overlay, and per-game workarounds. After a renderer initialization failure, the
Home error's **Options** action offers the failed local Switch game with the other
renderer when both are included. A graphics-memory failure offers 0.5× and the
other Safe Launch settings. Quick Settings shows the choice beside **Start in
safe mode** and waits for confirmation. Recovery applies to that game for one
session, and the next ordinary start uses the saved settings.

## For testing a game that stops the GPU

A game that stops the GPU freezes the picture, and Nightshade closes. These switches change how the Vulkan renderer runs that game, to find out what makes it go on: they are for testing, not for playing, and most make the game slower. They are in the settings file only, `/data/prosperoeden/config/prosperoeden.json`, as `"gpu_debug"` in the game's entry under `"games"`; there is no menu for them. Leave the game before editing the file; they apply the next time it starts. A switch left out keeps its default, and the OpenGL renderer ignores them all.

| In the file | Default | What it does |
|---|---|---|
| `coherent_storage` | `"atomics"` | Which of a shader's storage buffers it reads from where every part of the GPU writes, instead of from a cache near the part that runs it. A shader that waits for another part's write can be answered from a stale copy in that cache forever, and the GPU stops at whatever moment that happens. `"atomics"`: in shaders that use atomics, and the reads a game itself marks to skip the cache. `"compute"`: also every storage buffer of every compute shader. `"all"`: also every storage buffer of every shader. The more it covers, the slower. |
| `submit_sync` | `false` | `true`: the renderer waits for the GPU to finish each submission before it goes on, so no two run at once. Much slower. |
| `hcr` | `1` | How a draw the game makes conditional on a GPU result is decided: `0` Eden's way, `1` Eden's way except that the cases it approximates are worked out exactly, `2` every condition worked out on the CPU. |
| `compute_barriers` | `true` | `false`: Eden's own synchronization of compute work, without the barriers Nightshade adds around each dispatch. |
| `conditional_rendering` | `true` | `false`: the driver's conditional rendering (`VK_EXT_conditional_rendering`) is not used; the conditions are resolved the way Eden does on a driver without it. |
| `robustness2` | `false` | `true`: robust buffer and image access (`VK_EXT_robustness2`): a shader's read outside a buffer or image gives zeroes and its write there is dropped, stricter than the bounds check every session already has. Some speed. |

The title ID is written as the file has it, with capital letters. Final Fantasy Resonance (title ID `0100606026F12000`, [Oliv3rmoon/Nightshade#1](https://github.com/Oliv3rmoon/Nightshade/issues/1)), with every storage buffer of its compute shaders read past the cache:

```json
{ "games": { "0100606026F12000": { "gpu_debug": { "coherent_storage": "compute" } } } }
```

and with every switch named:

```json
{ "games": { "0100606026F12000": { "gpu_debug": { "coherent_storage": "all", "submit_sync": true, "hcr": 2,
                                                  "compute_barriers": true, "conditional_rendering": false } } } }
```

When the game starts, `stderr.log` has a line with the values it got, for example:

```
EDEN_GPU_DEBUG coherent=compute submit_sync=0 hcr=1 compute_barriers=1 conditional_rendering=1 robustness2=0 renderer=Vulkan
```

Changing the game's settings in the Library keeps them; take `"gpu_debug"` out of the file to go back to the defaults. A development build's `dev-settings.txt` has the same switches (`coherent_storage=compute`, `submit_sync=on`, `hcr=cpu`, `compute_barriers=off`, `conditional_rendering=off`, `robustness2=on`), and they go before the game's.

## Button mapping

**Settings > Controls > Vibration strength** sets how strong the DualSense vibrates, from 25% to 100% of what a game asks for; **Vibration** turns it off altogether.

**Settings > Controls > Button mapping** lists the game's buttons (A, B, X, Y, L, R, ZL, ZR, Plus, Minus and the two stick presses) with the DualSense button that presses each one. Left and right choose another DualSense button; when another game button had it, the two swap, so one DualSense button never presses two game buttons. Square puts every button back. The mapping applies to every controller.

A game can have its own: in its settings, **Controls**, set **Button mapping** to **This game**, then press Cross to change it. It starts as a copy of the one in Settings.

In a classic game, press **Touchpad + L1** to pause, then **Triangle** to open **Button mapping**. Left and Right change the selected button and swap assignments when needed. The changes are saved for Player 1 in this game and profile, and take effect when you resume. **Square** restores the active profile's mapping. Guest controllers use the profile mapping. The shortcut, reset and back buttons follow **Menu keybinds**.

The D-pad, the sticks and the [in-game shortcuts](../README.md#in-game-shortcuts) do not change. With the usual mapping the touchpad is the game's Minus; the Create button presses whatever the touchpad presses, unless it has a game button of its own.

## Compatibility reports

When you return from a game with a supported content identifier, Nightshade offers a compatibility report. **Not now** is selected first. To keep a local copy, choose the result that matches your session, review the JSON, and select **Export JSON**. The latest export is `config/compatibility-report.json` under Nightshade’s data folder.

The JSON contains the Nightshade release, system, core, game content identifier, and your chosen outcome. Cartridge reports identify the decoded game bytes. For CUE media the identifier covers the referenced track bytes without their names. For standalone disc images it identifies the image representation, and for Switch it identifies the main executable's embedded build ID. The preview and file contain the same data. Export saves a local file only.

## Classic save snapshots

Open a classic game's settings from the Library and press **Square** for **Save snapshots**. Choose **Before last play** or **After last save**, then confirm the restore. Square follows your **Menu keybinds**. The snapshots belong to the current game and player profile.

Nightshade verifies the snapshot against the game and keeps a recovery copy of the current save before replacing it. Choose **Before last restore** in the same menu to recover that copy. If a restore is interrupted, Nightshade checks it before the next launch. If the live save has changed since the restore started, the game stays closed so Nightshade can preserve the saves for recovery.

## Language and accessibility

The launcher follows the language the PS5 is set to: Arabic, Chinese (simplified and traditional), Czech, Danish, Dutch, Finnish, French, German, Greek, Hungarian, Indonesian, Italian, Japanese, Korean, Norwegian, Polish, Portuguese, Romanian, Russian, Spanish, Swedish, Thai, Turkish, Ukrainian and Vietnamese (with the regional variants the PS5 has for French, Portuguese and Spanish), and English otherwise. Arabic, Chinese, Greek, Japanese, Korean and Thai are drawn with the PS5's own system fonts. Arabic text runs right to left; the screens themselves are not mirrored. To use another one, put a file named `language.txt` holding its tag (for example `en-US` or `pt-BR`) in `/data/homebrew/PPSA99008`. The language *games* use is a separate setting, **Settings > Language**.

**Settings > Accessibility** has three switches. **Larger text** draws the menu's small text about a third larger. **High contrast** uses solid panels, brighter text and an outlined highlight. **Reduce motion** stops the background drifting and the screens sliding, in the menu and on the loading screen. There is no screen reader.

## Update notices

**Settings > Diagnostics > Update notices** (on by default) is the offer at the start when [homebrew.page](https://homebrew.page/ps5) lists a newer release of ProsperoEden (or, in a build that asks a GitHub repository's releases instead, when that repository has one; [Updating](INSTALL.md#updating)): the update dialog, or the **Update available** notification when the app cannot install it itself (see [Updating](INSTALL.md#updating)). **Skip** answers one start; switched off, the app opens without the offer every time. It still asks homebrew.page, and the About screen names the newer version beside the one running. In the settings file it is `"system": { "update_notices": false }`, and it applies the next time ProsperoEden opens.

## Test builds

**Settings > Diagnostics > Test builds** (off by default) lets **Update now** offer test builds too, in a build that asks a GitHub repository's releases (Nightshade's builds do): the repository's pre-releases, as well as its regular releases. Switched on, the check at the start asks the repository's list of releases instead of its newest one and offers the newest release of the version line you have, a test build or not: the releases with the same first two numbers as the running version and a higher third (1.010.008 and 1.010.009 for 1.010.007). Another line is never offered, however new: 1.011 (another title ID and folder) and 1.012 (the Switch 2 test line) not to an install of 1.010. The update dialog then says **Test build available** with the release's title, and the update is downloaded, checked against that release's own `SHA256SUMS` and installed as any other ([Updating](INSTALL.md#updating)). A test build can have new bugs; the version it replaced is kept ([Going back to the previous version](INSTALL.md#going-back-to-the-previous-version)). In the settings file it is `"system": { "test_builds": true }`, and it applies the next time Nightshade opens. A build that asks homebrew.page has no test builds, and asks it as usual.
