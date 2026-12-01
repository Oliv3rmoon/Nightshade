#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Test the offline classic achievement foundation against the pinned rcheevos source."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from achievement_host import achievement_objects

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("source", type=Path, help="local checkout of the official rcheevos dependency")
parser.add_argument("--fceumm", type=Path, help="also test transaction wiring with this real FCEUmm host library")
args = parser.parse_args()
if args.fceumm and not args.fceumm.is_file():
    parser.error("--fceumm requires a built FCEUmm host library")
if not args.source.is_dir():
    parser.error("the pinned rcheevos checkout must already exist for an offline test")

root = Path(__file__).resolve().parents[1]
sanitize = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"] if os.environ.get("SYSTEMS_SANITIZE") == "1" else []
with tempfile.TemporaryDirectory(prefix="nightshade-achievements-") as temporary:
    build = Path(temporary)
    includes, objects = achievement_objects(root, build, args.source, sanitize)
    digest = build / "self_update_sha256.o"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-g", *sanitize, "-c",
                    root / "headless/update_check/self_update_sha256.c", "-o", digest], check=True)
    objects.append(digest)
    binary = build / "check"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-g", "-pthread",
                    *includes, *sanitize, root / "headless/systems/achievement_session.cpp",
                    root / "headless/systems/achievement_client.cpp",
                    root / "headless/systems/achievement_http.cpp",
                    root / "headless/systems/achievement_session_check.cpp", *objects, "-o", binary], check=True)
    subprocess.run([binary], check=True, timeout=30)
    if args.fceumm:
        from retro_host_archive import archive_objects

        json_paths = [os.environ.get("JSON_INCLUDE", ""), "/usr/include", "/usr/local/include", "/opt/homebrew/include"]
        json_include = next((path for path in json_paths if path and (Path(path) / "nlohmann/json.hpp").is_file()), None)
        if not json_include:
            parser.error("Set JSON_INCLUDE to the directory containing nlohmann/json.hpp")
        session_binary = build / "session-check"
        session_sources = [root / "headless/systems" / file for file in (
            "achievement_session.cpp", "catalog.cpp", "retro_session.cpp", "rom_zip.cpp", "rom_7z.cpp",
            "retro_achievement_states_check.cpp")]
        command = [os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-g", "-pthread",
                   "-DNIGHTSHADE_ENABLE_ACHIEVEMENTS=1", *includes, *sanitize, *session_sources, *objects,
                   *archive_objects(root, temporary), "-o", session_binary]
        if json_include != "/usr/include":
            command += ["-isystem", json_include]
        if sys.platform != "darwin":
            command += ["-ldl"]
        subprocess.run(command, check=True)
        subprocess.run([session_binary, args.fceumm.resolve(), build / "fixtures"], check=True, timeout=30)
