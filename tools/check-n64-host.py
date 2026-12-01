#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the pinned N64 core through Nightshade's real EGL/session bridge on Linux."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import subprocess
import tempfile

from retro_host_archive import archive_objects

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("core", type=Path)
parser.add_argument("--output", type=Path, required=True)
parser.add_argument("--cpu", choices=["dynamic_recompiler", "cached_interpreter", "pure_interpreter"], default="dynamic_recompiler")
args = parser.parse_args()
if not args.core.is_file():
    parser.error("Build the pinned host core first")
receipt = json.loads((args.core.parent.parent/"build-receipt.json").read_text())
if receipt["core"] != "mupen64plus_next" or receipt["library_sha256"] != hashlib.sha256(args.core.read_bytes()).hexdigest():
    parser.error("The host library does not match its build receipt")
with tempfile.TemporaryDirectory(prefix="nightshade-n64-") as temp:
    binary = Path(temp)/"check"
    command = [os.environ.get("CXX", "c++"), "-x", "c++", "-std=c++20", "-Wall", "-Wextra", "-g",
               "-DGL_GLEXT_PROTOTYPES=1", "-I"+str(root/"third_party"), "-isystem", str(root/"tools/launcher/stb")]
    if os.environ.get("SYSTEMS_SANITIZE") == "1":
        command += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-DNIGHTSHADE_SANITIZE=1"]
    command += [str(root/p) for p in ["headless/systems/retro_n64_check.cpp", "headless/systems/retro_session.cpp",
                "headless/systems/catalog.cpp", "headless/update_check/self_update_sha256.c"]]
    command += [str(root / "headless/systems/rom_zip.cpp"), str(root / "headless/systems/rom_7z.cpp"), "-x", "none", *archive_objects(root, temp)]
    subprocess.run([*command, "-lGL", "-lEGL", "-ldl", "-o", str(binary)], check=True)
    env = dict(os.environ, EGL_PLATFORM="surfaceless", LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe")
    subprocess.run([str(binary), str(args.core.resolve()), str(Path(temp)/"fixtures"), str(args.output.resolve()), args.cpu, receipt["build_identity"]],
                   env=env, check=True, timeout=90)
