#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check core-option registration, per-game storage and failed-launch recovery."""
from pathlib import Path
import os
import subprocess
import tempfile

from retro_host_archive import archive_objects

root = Path(__file__).resolve().parents[1]
includes = [os.environ.get("JSON_INCLUDE", ""), "/usr/include", "/usr/local/include", "/opt/homebrew/include"]
include = next((p for p in includes if p and (Path(p) / "nlohmann/json.hpp").is_file()), None)
if not include:
    raise SystemExit("Set JSON_INCLUDE to the directory containing nlohmann/json.hpp")
with tempfile.TemporaryDirectory(prefix="nightshade-core-options-") as temp:
    binary = Path(temp) / "check"
    command = [os.environ.get("CXX", "c++"), "-x", "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-g",
               "-I" + str(root / "third_party")]
    if include != "/usr/include":
        command += ["-isystem", include]
    if os.environ.get("SYSTEMS_SANITIZE") == "1":
        command += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    command += [str(root / p) for p in ["headless/systems/catalog.cpp", "headless/systems/retro_session.cpp",
                "headless/systems/retro_options_check.cpp", "headless/update_check/self_update_sha256.c"]]
    command += [str(root / "headless/systems/rom_zip.cpp"), str(root / "headless/systems/rom_7z.cpp"), "-x", "none", *archive_objects(root, temp)]
    subprocess.run([*command, "-o", str(binary)], check=True)
    subprocess.run([str(binary), str(Path(temp) / "fixtures")], check=True)
