#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Launch the original Wii U diagnostic from a stable Nightshade Library key."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

from retro_host_archive import archive_objects


FIXTURE_SHA256 = "24839d6a8eb02062704fb167bf786c78a524655628f3af3a5ff52988311e1220"
EXECUTION = b"PASS: standalone Cemu loaded, linked, stepped, drew, and unloaded the original Prism Crossing RPX"


def build_library(work):
    root = Path(__file__).resolve().parents[1]
    candidates = [os.environ.get("JSON_INCLUDE"), "/usr/include", "/usr/local/include", "/opt/homebrew/include"]
    include = next((p for p in candidates if p and (Path(p) / "nlohmann/json.hpp").is_file()), None)
    if not include:
        raise SystemExit("Set JSON_INCLUDE to the directory containing nlohmann/json.hpp.")
    output = work / "wiiu-library"
    command = [os.environ.get("CXX", "c++"), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror"]
    if include != "/usr/include":
        command += ["-isystem", include]
    if os.environ.get("SYSTEMS_SANITIZE") == "1":
        command += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    subprocess.run([*command, root / "headless/systems/catalog.cpp", root / "tools/wiiu-diagnostic/library.cpp",
                    *archive_objects(root, work, seven_zip=False), "-o", output], check=True, timeout=120)
    return output


def resolve(catalog, library, key):
    result = subprocess.run([catalog, library, key], stdout=subprocess.PIPE, timeout=10)
    if result.returncode:
        raise SystemExit("Nightshade could not open the selected Wii U Library entry.")
    metadata, delimiter, image = result.stdout.partition(b"\n")
    if not delimiter or hashlib.sha256(image).hexdigest() != FIXTURE_SHA256:
        raise SystemExit("This diagnostic only runs the original audited Prism Crossing executable.")
    return json.loads(metadata), image


def run(catalog, library, runtime, key, work, require_vulkan):
    selected, image = resolve(catalog, library, key)
    fixture = work / "prism-crossing.rpx"
    fixture.write_bytes(image)
    profile = work / "profile"
    profile.mkdir()
    env = dict(os.environ, HOME=str(profile), XDG_CONFIG_HOME=str(profile / "config"),
               XDG_DATA_HOME=str(profile / "data"), XDG_CACHE_HOME=str(profile / "cache"))
    env.setdefault("LP_NUM_THREADS", "2")
    print(f"Nightshade Library selected {selected['key']} ({selected['format']})", flush=True)
    try:
        result = subprocess.run([runtime, fixture], cwd=work, env=env, stdout=subprocess.PIPE, timeout=30)
    except subprocess.TimeoutExpired as error:
        raise SystemExit("The standalone Cemu diagnostic timed out.") from error
    print(result.stdout.decode(errors="replace").rstrip(), flush=True)
    if (result.returncode or EXECUTION not in result.stdout or
            (require_vulkan and result.stdout.count(b"Vulkan readback matched frame ") != 6)):
        raise SystemExit("The standalone Cemu diagnostic did not complete the requested runtime checks.")
    after, after_image = resolve(catalog, library, key)
    refreshed = json.loads(subprocess.check_output([catalog, library], timeout=10))
    if after != selected or after_image != image or not any(entry["key"] == key for entry in refreshed):
        raise SystemExit("The selected Wii U entry changed during the session.")
    print(f"Returned to the Nightshade Library with the same game key {key} and original file.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--library", type=Path, required=True, help="Existing Wii U Library directory")
    command = parser.add_mutually_exclusive_group(required=True)
    command.add_argument("--list", action="store_true", help="List candidate RPX and WUHB Library entries")
    command.add_argument("--game-key", help="Stable Nightshade game key to launch")
    parser.add_argument("--runtime", type=Path, help="cemu-homebrew-host from the standalone Cemu SDK check")
    parser.add_argument("--require-vulkan", action="store_true", help="Require six exact TV and GamePad GPU readbacks")
    args = parser.parse_args()
    if args.game_key is not None and not args.runtime:
        parser.error("--game-key requires --runtime")
    if args.list and (args.runtime or args.require_vulkan):
        parser.error("--runtime and --require-vulkan apply only to --game-key")
    library = args.library.absolute()
    with tempfile.TemporaryDirectory(prefix="nightshade-wiiu-library-") as temporary:
        work = Path(temporary)
        catalog = build_library(work)
        if args.list:
            subprocess.run([catalog, library], check=True, timeout=10)
        else:
            run(catalog, library, args.runtime.resolve(strict=True), args.game_key, work, args.require_vulkan)


if __name__ == "__main__":
    main()
