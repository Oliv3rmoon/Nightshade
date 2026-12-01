#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the classic ROM ZIP reader without a console or core."""
import os
from pathlib import Path
import subprocess
import tempfile

from retro_host_archive import archive_objects

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="nightshade-rom-zip-") as work:
    binary = Path(work) / "check"
    sources = [root / "headless/systems" / name for name in ("rom_zip.cpp", "rom_zip_check.cpp")]
    flags = [os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
             "-I" + str(root / "third_party")]
    if os.environ.get("SYSTEMS_SANITIZE") == "1":
        flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    subprocess.run([*flags, *sources, *archive_objects(root, work, seven_zip=False), "-o", binary], check=True)
    subprocess.run([binary], check=True)
