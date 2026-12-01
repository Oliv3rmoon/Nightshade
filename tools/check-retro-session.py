#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run Nightshade's libretro session against a real host core and original diagnostic ROMs."""
from pathlib import Path
import argparse
import os
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("core", type=Path, help="path to the built libretro shared library")
parser.add_argument("--core-id", choices=["mgba", "fceumm", "bsnes", "melondsds"], default="mgba")
parser.add_argument("--host-architecture", choices=["arm64", "x86_64"],
                    help="Compile the macOS session check for this core architecture")
parser.add_argument("--ds-jit", choices=["enabled", "disabled"],
                    help="Require the DS core's JIT option and run in the selected mode")
args = parser.parse_args()
if args.host_architecture and sys.platform != "darwin":
    parser.error("--host-architecture is only supported on macOS")
if args.ds_jit and args.core_id != "melondsds":
    parser.error("--ds-jit requires --core-id melondsds")
if not args.core.is_file():
    parser.error("build the host core with tools/build-retro-core.py first")
includes = [os.environ.get("JSON_INCLUDE", ""), "/usr/include", "/usr/local/include", "/opt/homebrew/include"]
include = next((p for p in includes if p and (Path(p) / "nlohmann/json.hpp").is_file()), None)
if not include:
    parser.error("Set JSON_INCLUDE to the directory containing nlohmann/json.hpp")
with tempfile.TemporaryDirectory(prefix="nightshade-retro-") as temp:
    binary = Path(temp) / "session-check"
    check = {"fceumm": "retro_nes_check.cpp", "bsnes": "retro_snes_check.cpp", "mgba": "retro_session_check.cpp",
             "melondsds": "retro_ds_check.cpp"}[args.core_id]
    sources = ["headless/systems/catalog.cpp", "headless/systems/retro_session.cpp", "headless/systems/" + check,
               "headless/update_check/self_update_sha256.c"]
    command = [os.environ.get("CXX", "c++"), "-x", "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-g",
               "-I" + str(root / "third_party"), *[str(root / p) for p in sources], "-o", str(binary)]
    if sys.platform != "darwin":
        command += ["-ldl"]
    if include != "/usr/include":
        command += ["-isystem", include]
    if args.host_architecture:
        command += ["-arch", args.host_architecture]
    if os.environ.get("SYSTEMS_SANITIZE") == "1":
        command += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    subprocess.run(command, check=True)
    run = [str(binary), str(args.core.resolve()), str(Path(temp) / "fixtures")]
    if args.ds_jit:
        run.append(args.ds_jit)
    subprocess.run(run, check=True)
