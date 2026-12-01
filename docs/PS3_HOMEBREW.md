# PlayStation 3 homebrew host proof

Copper Relay is an original freestanding PowerPC64 ELF built with PS3DEV and the public PSL1GHT process and TTY APIs. On Apple Silicon, stock RPCS3 `0.0.44-20682-df28607d` ran it with the static PPU interpreter and an empty `dev_flash`. The check requires the exact guest text `Copper Relay: PPU process and TTY are responding.`, the guest exit status `0`, and the host exit status `0`.

Nightshade's PlayStation 3 entry remains **Planned**. The check runs the upstream desktop executable and verifies its PPU, process and TTY behavior. Graphics, audio, controllers, Nightshade Session integration and PS5 availability remain unverified.

## Reproduce on macOS arm64

| Input | Pin | SHA-256 |
| --- | --- | --- |
| RPCS3 release archive | [Build 0.0.44-20682](https://github.com/RPCS3/rpcs3-binaries-mac-arm64/releases/tag/build-df28607d0bab0a298fc35bc07bbe7d40e01e7e38) | `82ae8dabfdf21abc7d7261eb57d620663d469dbd96bd91d7ec2c4a4874cad78b` |
| Extracted `RPCS3.app/Contents/MacOS/rpcs3` | `df28607d0bab0a298fc35bc07bbe7d40e01e7e38` | `92d6615ece4caf3f6fbe4fd87f53e735fd8a2c67bb1a682335361b916f286ade` |
| PS3DEV macOS ARM64 SDK archive | [Nightly 2026-11-16](https://github.com/ps3dev/ps3dev/releases/tag/nightly-2026-11-16) | `7b3bd0e53f871b36df694f25a773f3de9a9380bdd7ee0f3d1eaf80b95f57c0db` |
| RPCS3 module defaults | [Pinned `sys_prx.cpp`](https://github.com/RPCS3/rpcs3/blob/df28607d0bab0a298fc35bc07bbe7d40e01e7e38/rpcs3/Emu/Cell/lv2/sys_prx.cpp) | `8af9811e40271423c1d209162eee0d84cc3b94a02bb209778510ff69da0da58a` |
| Rebuilt `copper-relay.elf` | Original source under `tools/ps3-diagnostic` | `d9056d234bbef85c42457e419e455795283ab93331cd29619dbdb20ce62f5207` |

Extract the pinned bundles and save the raw pinned `sys_prx.cpp`. Run the check from the Nightshade checkout using an existing working directory outside macOS's system temporary directory. RPCS3 rejects a user profile located there.

```sh
mkdir -p build/ps3-host-check
python3 tools/check-ps3-homebrew.py \
  --rpcs3 /path/to/RPCS3.app/Contents/MacOS/rpcs3 \
  --sys-prx-source /path/to/sys_prx.cpp \
  --ps3dev /path/to/extracted/ps3dev \
  --work-directory build/ps3-host-check
```

The checker rebuilds the authored ELF, verifies the exact executable, module source and fixture hashes, and runs RPCS3 headless under a fresh profile. The SDK contains PSL1GHT revision `dd4e8c9be744e3273d665c393fa6d97a87402e2e` and GNU PPU compiler 13.2.0. The fixture links with its own ordinary PPU entry descriptor and performs a process ID check, a TTY write and a clean process exit. The build uses GNU make and produces a statically linked plain ELF.

RPCS3 defaults some system libraries to low-level emulation, which requires firmware. Its built-in `Libraries Control` settings select RPCS3's own high-level implementations for this diagnostic, and the frontend uses its Null renderer. The check confirms that its fresh `dev_flash` stays empty. [RPCS3 loader source](https://github.com/RPCS3/rpcs3/blob/df28607d0bab0a298fc35bc07bbe7d40e01e7e38/rpcs3/Emu/System.cpp#L2827), [RPCS3 maintainer explanation](https://github.com/RPCS3/rpcs3/issues/19288).

The next host milestone is an original rendered and input-responsive fixture plus a Nightshade launch path. Native status requires a supported PS5 SDK build and a runtime test of that path.
