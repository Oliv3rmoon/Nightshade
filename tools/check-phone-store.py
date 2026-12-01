#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the phone transfer store against independent processes and temporary files."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="nightshade-phone-store-") as temporary:
    work = Path(temporary)
    flags = (["-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
             if os.environ.get("SYSTEMS_SANITIZE") == "1" else [])
    digest = work / "sha256.o"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-g", *flags,
                    "-Dself_update_sha256_add=phone_store_check_sha256_add", "-c",
                    root / "headless/update_check/self_update_sha256.c", "-o", digest], check=True)
    binary = work / "phone-store-check"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-g", "-pthread", "-Wall", "-Wextra", "-Werror", *flags,
                    root / "headless/remote/phone_store.cpp", root / "headless/remote/phone_store_check.cpp",
                    digest, "-o", binary], check=True)
    game_folder = work / "games"
    game_folder.mkdir()
    subprocess.run([binary, game_folder], check=True, timeout=30)
