#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile and exercise the actual multi-system scanner against temporary filesystem fixtures."""
import os
from pathlib import Path
import subprocess
import tempfile
from retro_host_archive import archive_objects

root = Path(__file__).resolve().parents[1]
includes = [os.environ.get("JSON_INCLUDE", ""), "/usr/include", "/usr/local/include", "/opt/homebrew/include"]
include = next((p for p in includes if p and (Path(p) / "nlohmann/json.hpp").is_file()), None)
if not include:
    raise SystemExit("Set JSON_INCLUDE to the directory containing nlohmann/json.hpp")
with tempfile.TemporaryDirectory(prefix="nightshade-systems-") as temp:
    executable = Path(temp) / "check-systems"
    command = [os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-g",
               str(root / "headless/systems/catalog.cpp"),
               str(root / "headless/systems/catalog_check.cpp"),
               str(root / "headless/systems/homebrew_3ds_check.cpp"), "-o", str(executable)]
    # GCC's libstdc++ uses include_next for libc headers; promoting /usr/include to
    # an explicit -isystem path breaks that ordering. It is already searched.
    if include != "/usr/include":
        command += ["-isystem", include]
    if os.environ.get("SYSTEMS_SANITIZE") == "1":
        command += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    subprocess.run([*command, *archive_objects(root, temp, seven_zip=False)], check=True)
    subprocess.run([str(executable), str(Path(temp) / "library")], check=True)
