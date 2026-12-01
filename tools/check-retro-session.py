#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run Nightshade's libretro session against a real host core and original diagnostic ROMs."""
from pathlib import Path
import argparse
import bz2
import hashlib
import json
import os
import subprocess
import sys
import tempfile

from retro_host_archive import archive_objects
from retro_source import patch_identity

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("core", type=Path, help="path to the built libretro shared library")
checks = {"fceumm": "retro_nes_check.cpp", "bsnes": "retro_snes_check.cpp", "mgba": "retro_session_check.cpp",
          "melondsds": "retro_ds_check.cpp", "mesen": "retro_vs_check.cpp", "mesens": "retro_satellaview_check.cpp",
          "swanstation": "retro_ps1_check.cpp", "gearsystem": "retro_gearsystem_check.cpp",
          "mednafen_pce": "retro_pce_check.cpp", "gw": "retro_gw_check.cpp", "blastem": "retro_genesis_check.cpp",
          "geolith": "retro_neogeo_check.cpp", "mednafen_saturn": "retro_saturn_check.cpp"}
parser.add_argument("--core-id", choices=checks, default="mgba")
parser.add_argument("--host-architecture", choices=["arm64", "x86_64"],
                    help="Compile the macOS session check for this core architecture")
parser.add_argument("--seven-zip", type=Path,
                    help="7zz/7z executable for also testing original diagnostics in solid 7z archives")
parser.add_argument("--chdman", type=Path,
                    help="chdman executable for also testing original disc diagnostics on CHD")
parser.add_argument("--ds-jit", choices=["enabled", "disabled"],
                    help="Require the DS core's JIT option and run in the selected mode")
args = parser.parse_args()
if args.host_architecture and sys.platform != "darwin":
    parser.error("--host-architecture is only supported on macOS")
if args.ds_jit and args.core_id != "melondsds":
    parser.error("--ds-jit requires --core-id melondsds")
if args.seven_zip and (args.core_id in {"melondsds", "swanstation", "mednafen_saturn"} or not args.seven_zip.is_file()):
    parser.error("--seven-zip needs an existing archiver executable and a supported cartridge core")
if args.chdman and (args.core_id not in {"swanstation", "mednafen_pce", "blastem", "mednafen_saturn"} or not args.chdman.is_file()):
    parser.error("--chdman needs an existing executable and a supported CD core")
if not args.core.is_file():
    parser.error("build the host core with tools/build-retro-core.py first")
receipt_bound = args.core_id in {"mesen", "mesens", "swanstation", "gearsystem", "mednafen_pce", "gw", "blastem",
                                "geolith", "mednafen_saturn"}
if receipt_bound:
    receipt_path = args.core.resolve().parent.parent / "build-receipt.json"
    if not receipt_path.is_file():
        parser.error(f"the {args.core_id} host library needs its adjacent Nightshade build receipt")
    receipt = json.loads(receipt_path.read_text())
    pin = json.loads((root / "tools/retro-cores.json").read_text())["cores"][args.core_id]
    identity = pin["revision"]
    patches, dependencies = pin.get("patches", []), pin.get("dependencies", {})
    if patches or dependencies:
        chain = identity + "\n" + "".join(patch_identity(patch) for patch in patches)
        chain += "".join(name + ":" + dependency["revision"] + "\n" for name, dependency in sorted(dependencies.items()))
        identity += "+" + hashlib.sha256(chain.encode()).hexdigest()[:16]
    if (receipt.get("core") != args.core_id or receipt.get("platform") != "host" or
            receipt.get("revision") != pin["revision"] or receipt.get("build_identity") != identity or
            receipt.get("library_sha256") != hashlib.sha256(args.core.read_bytes()).hexdigest()):
        parser.error(f"the library and receipt must match the pinned {args.core_id} host core")
includes = [os.environ.get("JSON_INCLUDE", ""), "/usr/include", "/usr/local/include", "/opt/homebrew/include"]
include = next((p for p in includes if p and (Path(p) / "nlohmann/json.hpp").is_file()), None)
if not include:
    parser.error("Set JSON_INCLUDE to the directory containing nlohmann/json.hpp")
with tempfile.TemporaryDirectory(prefix="nightshade-retro-") as temp:
    binary = Path(temp) / "session-check"
    check = checks[args.core_id]
    sources = ["headless/systems/catalog.cpp", "headless/systems/retro_session.cpp", "headless/systems/" + check,
               "headless/update_check/self_update_sha256.c"]
    command = [os.environ.get("CXX", "c++"), "-x", "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-g",
               "-I" + str(root / "third_party"), *[str(root / p) for p in sources], "-o", str(binary)]
    command += [str(root / "headless/systems/rom_zip.cpp"), str(root / "headless/systems/rom_7z.cpp"), "-x", "none",
                *archive_objects(root, temp, args.host_architecture)]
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
    if receipt_bound:
        run.append(identity)
    if args.core_id == "gw":
        raw_dir = Path(temp) / "gw-raw"
        packed = Path(temp) / "compressed.mgw"
        subprocess.run([binary, "--write-archive-fixtures", raw_dir], check=True)
        packed.write_bytes(bz2.compress((raw_dir / "orbital-survey.mgw").read_bytes()))
        run.append(str(packed))
    if args.core_id == "blastem":
        run.append("--segacd")
    if args.chdman:
        disc_directory = Path(temp) / "chd-input"
        chd = disc_directory / "diagnostic.chd"
        fixture = {"swanstation": "ps1", "mednafen_pce": "pce", "blastem": "segacd",
                   "mednafen_saturn": "saturn"}[args.core_id]
        subprocess.run([binary, f"--write-{fixture}-fixtures", disc_directory], check=True)
        cue = {"blastem": "dual-survey.cue", "mednafen_saturn": "tidal-signal.cue"}.get(args.core_id, "diagnostic.cue")
        create = [args.chdman.resolve(), "createcd", "-i", disc_directory / cue, "-o", chd]
        if args.core_id == "blastem":
            create += ["-c", "cdlz,cdzl,cdfl"]
            run.append("--chd")
        subprocess.run(create, check=True)
        run.append(str(chd))
    if args.seven_zip:
        fixtures = Path(temp) / "archive-input"
        cartridges = fixtures / "cartridges"
        packed = Path(temp) / "archives"
        packed.mkdir()
        subprocess.run([binary, "--write-archive-fixtures", cartridges], check=True)
        (fixtures / "readme.txt").write_text("synthetic cartridge fixture", encoding="utf-8")
        for cartridge in sorted(cartridges.iterdir()):
            subprocess.run([args.seven_zip.resolve(), "a", "-t7z", "-m0=LZMA2", "-ms=on", "-bso0",
                            packed / (cartridge.name + ".7z"), Path("cartridges") / cartridge.name, "readme.txt"],
                           cwd=fixtures, check=True)
        run.append(str(packed))
    subprocess.run(run, check=True)
