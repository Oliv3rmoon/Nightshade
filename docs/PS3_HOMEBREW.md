# PlayStation 3 homebrew host launch

Copper Relay is an original freestanding PowerPC64 ELF built with PS3DEV and the public PSL1GHT process and TTY APIs. On Apple Silicon, stock RPCS3 `0.0.44-20682-df28607d` ran it with the static PPU interpreter and an empty `dev_flash`. The check requires the exact guest text `Copper Relay: PPU process and TTY are responding.`, the guest exit status `0`, and the host exit status `0`.

Copper Panel adds a Vulkan window and an emulated controller check on the same stock build. The guest submits 1280 × 720 RSX framebuffers with an amber center. The stock keyboard handler maps `X` to Cross and the guest presents a mint center after the press, then returns to amber after the release. The diagnostic exits cleanly after that sequence.

The Nightshade host runner scans for PS3 PPU ELF homebrew using the shared Library catalog. It resolves the selected game key, starts a verified copy in a fresh RPCS3 profile, and refreshes the Library when the emulator exits. The source remains in place. The host runner is available on Apple Silicon. Audio and the PS5 runtime remain unverified, and the console entry still reads **Planned**.

## Reproduce on macOS arm64

| Input | Pin | SHA-256 |
| --- | --- | --- |
| RPCS3 release archive | [Build 0.0.44-20682](https://github.com/RPCS3/rpcs3-binaries-mac-arm64/releases/tag/build-df28607d0bab0a298fc35bc07bbe7d40e01e7e38) | `82ae8dabfdf21abc7d7261eb57d620663d469dbd96bd91d7ec2c4a4874cad78b` |
| Extracted `RPCS3.app/Contents/MacOS/rpcs3` | `df28607d0bab0a298fc35bc07bbe7d40e01e7e38` | `92d6615ece4caf3f6fbe4fd87f53e735fd8a2c67bb1a682335361b916f286ade` |
| PS3DEV macOS ARM64 SDK archive | [Nightly 2026-11-16](https://github.com/ps3dev/ps3dev/releases/tag/nightly-2026-11-16) | `7b3bd0e53f871b36df694f25a773f3de9a9380bdd7ee0f3d1eaf80b95f57c0db` |
| RPCS3 module defaults | [Pinned `sys_prx.cpp`](https://github.com/RPCS3/rpcs3/blob/df28607d0bab0a298fc35bc07bbe7d40e01e7e38/rpcs3/Emu/Cell/lv2/sys_prx.cpp) | `8af9811e40271423c1d209162eee0d84cc3b94a02bb209778510ff69da0da58a` |
| Rebuilt `copper-relay.elf` | Original source under `tools/ps3-diagnostic` | `d9056d234bbef85c42457e419e455795283ab93331cd29619dbdb20ce62f5207` |
| Rebuilt `copper-panel.elf` | Original source under `tools/ps3-diagnostic` | `56afe701f02ba0ae890fd4b82966b6b03c608c769ed0fabbf21036fe4d030503` |

Extract the pinned bundles and save the raw pinned `sys_prx.cpp`. The host Library uses `nlohmann/json.hpp` to report the selected game. Set `JSON_INCLUDE` to its include root if it is installed outside the standard include directories. Run the check from the Nightshade checkout using an existing working directory where RPCS3 accepts its temporary profile.

```sh
mkdir -p build/ps3-host-check
python3 tools/check-ps3-homebrew.py \
  --rpcs3 /path/to/RPCS3.app/Contents/MacOS/rpcs3 \
  --sys-prx-source /path/to/sys_prx.cpp \
  --ps3dev /path/to/extracted/ps3dev \
  --work-directory build/ps3-host-check
```

The checker rebuilds the authored ELF and verifies the emulator, module source and fixture hashes. The SDK contains PSL1GHT revision `dd4e8c9be744e3273d665c393fa6d97a87402e2e` and GNU PPU compiler 13.2.0. The fixture links with its own PPU entry descriptor and performs a process ID check, a TTY write and a clean process exit. The build uses GNU make and produces a statically linked plain ELF.

To run a previously built fixture, replace `--ps3dev` with `--library /path/to/ps3/games` and `--game-key nightshade-system:ps3:local:copper-relay.elf`. The final key component is the path relative to the selected Library folder. Use the Copper Panel key with `--panel` for the graphics and input fixture.

RPCS3 defaults some system libraries to low-level emulation, which requires firmware. Its built-in `Libraries Control` settings select RPCS3's own high-level implementations for this diagnostic, and the frontend uses its Null renderer. The check confirms that its fresh `dev_flash` stays empty. [RPCS3 loader source](https://github.com/RPCS3/rpcs3/blob/df28607d0bab0a298fc35bc07bbe7d40e01e7e38/rpcs3/Emu/System.cpp#L2827), [RPCS3 maintainer explanation](https://github.com/RPCS3/rpcs3/issues/19288).

## Reproduce the graphics and input check

Run the same command with `--panel --keep-evidence`. The pinned check builds Copper Panel and opens a Vulkan game window with RPCS3's stock keyboard mapping. Focus the game window and press and release `X` after the amber center appears. The center briefly changes to mint, returns to amber, and the window closes. For frame evidence, use the game window's `F12` screenshot shortcut once on amber and again while the center is mint. The runner prints the isolated directory containing logs and captured screenshots. [RPCS3 keyboard mapping](https://github.com/RPCS3/rpcs3/blob/df28607d0bab0a298fc35bc07bbe7d40e01e7e38/rpcs3/Input/keyboard_pad_handler.cpp), [RPCS3 screenshot shortcut](https://github.com/RPCS3/rpcs3/blob/df28607d0bab0a298fc35bc07bbe7d40e01e7e38/rpcs3/rpcs3qt/shortcut_settings.cpp).

The checker requires the ordered guest TTY lines for RSX initialization, the initial amber flip, the mint flip on Cross press, and the final amber flip on release. It also confirms the Vulkan and keyboard configuration, guest and host exit status `0`, and an empty `dev_flash`. Independent inspection of the two captured 1280 × 720 frames confirmed RGB `(232, 135, 66)` at the amber center and `(98, 227, 182)` at the mint center, with the surrounding panel and background colors unchanged.

Native status requires a supported PS5 SDK build and a runtime test of that path.
