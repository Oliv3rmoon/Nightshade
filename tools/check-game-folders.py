#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check read-only game-folder discovery and persisted library roots on a host."""
import os
from pathlib import Path
import subprocess
import tempfile
from retro_host_archive import archive_objects

root = Path(__file__).resolve().parents[1]
includes = [os.environ.get("JSON_INCLUDE"), "/usr/include", "/usr/local/include", "/opt/homebrew/include"]
include = next((path for path in includes if path and (Path(path) / "nlohmann/json.hpp").is_file()), None)
if not include:
    raise SystemExit("Set JSON_INCLUDE to the directory that contains nlohmann/json.hpp")

flags = [os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-g", "-pthread"]
sanitize = os.environ.get("SYSTEMS_SANITIZE") == "1"
instrumentation = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"] if sanitize else []
if include != "/usr/include":
    flags += ["-isystem", include]
with tempfile.TemporaryDirectory(prefix="nightshade-game-folders-") as temporary:
    work = Path(temporary)
    digest = work / "sha256.o"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", *instrumentation, "-c",
                    root / "headless/update_check/self_update_sha256.c", "-o", digest], check=True)
    systems = root / "headless/systems"
    codecs = archive_objects(root, temporary, seven_zip=False)
    for name, dependency in (("discovery", []), ("library_roots", [digest, systems / "discovery.cpp"])):
        executable = work / (name + "-check")
        fixtures = work / (name + "-fixtures")
        fixtures.mkdir()
        subprocess.run([*flags, *instrumentation, systems / "catalog.cpp", systems / (name + ".cpp"),
                        systems / (name + "_check.cpp"), *dependency, *codecs, "-o", executable], check=True)
        subprocess.run([executable, fixtures], check=True, timeout=30)
