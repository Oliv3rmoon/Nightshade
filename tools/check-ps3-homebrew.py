#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the original Copper Relay PPU diagnostic in the pinned stock macOS RPCS3."""

import argparse
import hashlib
import os
from pathlib import Path
import platform
import re
import subprocess
import tempfile


RPCS3_REVISION = "df28607d0bab0a298fc35bc07bbe7d40e01e7e38"
RPCS3_SHA256 = "92d6615ece4caf3f6fbe4fd87f53e735fd8a2c67bb1a682335361b916f286ade"
MODULE_TABLE_SHA256 = "8af9811e40271423c1d209162eee0d84cc3b94a02bb209778510ff69da0da58a"
FIXTURE_SHA256 = "d9056d234bbef85c42457e419e455795283ab93331cd29619dbdb20ce62f5207"
MARKER = b"Copper Relay: PPU process and TTY are responding.\n"


def pinned_bytes(path, digest):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise SystemExit(f"SHA-256 mismatch for {path}")
    return data


def config_text(source):
    table = source.decode().split("g_prx_list\n{", 1)[1].split("};", 1)[0]
    defaults = set(re.findall(r'\{\s*"([A-Za-z0-9._/-]+)"\s*,\s*0\s*\}', table))
    defaults.add("libsysmodule.sprx")
    module_preferences = "".join(f"    - '{name}:hle'\n" for name in sorted(defaults))
    return (
        "Core:\n"
        "  PPU Decoder: Interpreter (static)\n"
        "  SPU Decoder: Interpreter (static)\n"
        "  Libraries Control:\n"
        f"{module_preferences}"
        "Video:\n"
        "  Renderer: Null\n"
        "Audio:\n"
        "  Renderer: Null\n"
        "Miscellaneous:\n"
        "  Exit RPCS3 when process finishes: true\n"
    )


def run_diagnostic(rpcs3, modules, sdk, work):
    fixture_source = Path(__file__).resolve().parent / "ps3-diagnostic"
    build = work / "fixture"
    subprocess.run(
        ["make", "-C", fixture_source, f"PS3DEV={sdk}", f"PSL1GHT={sdk}", f"BUILD_DIR={build}"],
        check=True,
        timeout=60,
    )
    fixture = build / "copper-relay.elf"
    pinned_bytes(fixture, FIXTURE_SHA256)
    profile = work / "profile"
    firmware = profile / "Library/Application Support/rpcs3/dev_flash"
    firmware.mkdir(parents=True)
    (profile / "Documents").mkdir()
    config = work / "settings.yml"
    config.write_text(config_text(modules), encoding="utf-8")
    env = dict(os.environ, HOME=str(profile), CFFIXED_USER_HOME=str(profile),
               XDG_CONFIG_HOME=str(work / "config"), XDG_CACHE_HOME=str(work / "cache"),
               XDG_DATA_HOME=str(work / "data"))
    result = subprocess.run(
        [rpcs3, "--headless", "--config", config, fixture],
        cwd=work,
        env=env,
        capture_output=True,
        timeout=30,
    )
    logs = profile / "Library/Caches/rpcs3"
    tty = logs / "TTY.log"
    rpc_log = logs / "RPCS3.log"
    log = rpc_log.read_text(encoding="utf-8", errors="replace") if rpc_log.is_file() else ""
    if (result.returncode != 0 or not tty.is_file() or tty.read_bytes() != MARKER
            or "_sys_process_exit3(status=0)" not in log or "Process finished" not in log
            or "PPU Decoder: Interpreter (static)" not in log or any(firmware.iterdir())):
        output = (result.stdout + result.stderr).decode(errors="replace")
        raise SystemExit(f"RPCS3 diagnostic failed (host exit {result.returncode})\n"
                         f"{output[-3000:]}\n{log[-5000:]}")
    print(f"Stock RPCS3 {RPCS3_REVISION}, macOS arm64, static PPU interpreter")
    print(MARKER.decode().rstrip())
    print(f"Guest exit 0, host exit 0, empty dev_flash, fixture SHA-256 {FIXTURE_SHA256}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rpcs3", type=Path, required=True, help="Pinned RPCS3.app executable")
    parser.add_argument("--sys-prx-source", type=Path, required=True, help="Pinned RPCS3 sys_prx.cpp")
    parser.add_argument("--ps3dev", type=Path, required=True, help="Extracted arm64 PS3DEV nightly SDK")
    parser.add_argument("--work-directory", type=Path, required=True,
                        help="Existing working directory outside macOS's temporary directory")
    args = parser.parse_args()
    if platform.system() != "Darwin" or platform.machine() != "arm64":
        parser.error("This check is pinned to macOS arm64")
    rpcs3 = args.rpcs3.resolve(strict=True)
    pinned_bytes(rpcs3, RPCS3_SHA256)
    modules = pinned_bytes(args.sys_prx_source, MODULE_TABLE_SHA256)
    work_directory = args.work_directory.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="nightshade-ps3-", dir=work_directory) as temporary:
        run_diagnostic(rpcs3, modules, args.ps3dev.resolve(strict=True), Path(temporary))


if __name__ == "__main__":
    main()
