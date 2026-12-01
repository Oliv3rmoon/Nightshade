#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run an original Pokémon Mini diagnostic through Nightshade and the pinned host core."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

from retro_host_archive import archive_objects
from retro_source import patch_identity

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("core", type=Path)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()
if not args.core.is_file():
    parser.error("Build the pinned pokemini host core first")
receipt_path = args.core.parent.parent / "build-receipt.json"
if not receipt_path.is_file():
    parser.error("The host library needs its adjacent Nightshade build receipt")
receipt = json.loads(receipt_path.read_text())
pin = json.loads((root / "tools/retro-cores.json").read_text())["cores"]["pokemini"]
identity = pin["revision"]
if patches := pin.get("patches", []):
    chain = identity + "\n" + "".join(patch_identity(patch) for patch in patches)
    identity += "+" + hashlib.sha256(chain.encode()).hexdigest()[:16]
if (receipt.get("core") != "pokemini" or receipt.get("platform") != "host" or
        receipt.get("build_identity") != identity or
        receipt.get("library_sha256") != hashlib.sha256(args.core.read_bytes()).hexdigest()):
    parser.error("The library and build receipt must match the pinned Pokémon Mini host core")

with tempfile.TemporaryDirectory(prefix="nightshade-pokemini-") as work:
    binary = Path(work) / "check"
    command = [os.environ.get("CXX", "c++"), "-x", "c++", "-std=c++20", "-Wall", "-Wextra", "-g",
               "-I" + str(root / "third_party"), "-isystem", str(root / "tools/launcher/stb")]
    if os.environ.get("SYSTEMS_SANITIZE") == "1":
        command += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    sources = ["headless/systems/retro_pokemini_check.cpp", "headless/systems/retro_session.cpp",
               "headless/systems/catalog.cpp", "headless/systems/rom_zip.cpp", "headless/systems/rom_7z.cpp",
               "headless/update_check/self_update_sha256.c"]
    command += [str(root / path) for path in sources]
    subprocess.run([*command, "-x", "none", *archive_objects(root, work),
                    "-ldl", "-o", str(binary)], check=True)
    subprocess.run([str(binary), str(args.core.resolve()), str(Path(work) / "fixtures"),
                    str(args.output.resolve()), identity], timeout=60, check=True)
