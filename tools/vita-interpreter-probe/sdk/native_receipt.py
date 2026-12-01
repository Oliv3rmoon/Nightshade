#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Record and verify an opt-in Vita3K PS5 SDK link bundle. No console execution is implied."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

TOOLS = Path(__file__).resolve().parents[2]
ROOT = TOOLS.parent
sys.path.insert(0, str(TOOLS))
from retro_source import digest

VITA_PIN = "5ca83a84d636d7f35ea5091763d18e11af914d4d"
INTERPRETER_PIN = "c3df30cc84f64c618f0fef234b1792c8d2bafa8a"
CORE = "vita3k-native.o"
PROBE = "vita-link-probe.elf"
RECEIPT = "build-receipt.json"
INPUTS = (
    "tools/vita-interpreter-probe/vita3k/vita3k-runtime.patch",
    "tools/vita-interpreter-probe/vita3k/cubeb-ps5.patch",
    "tools/vita-interpreter-probe/patches/touchhle-ripple-lights-neon.patch",
    "tools/vita-interpreter-probe/sdk/touchhle-freestanding.patch",
    "tools/vita-interpreter-probe/sdk/touchhle-runtime.patch",
    "tools/vita-interpreter-probe/sdk/vita_cpu_bridge.h",
    "tools/vita-interpreter-probe/sdk/src/lib.rs",
    "tools/vita-interpreter-probe/sdk/Cargo.toml",
    "tools/vita-interpreter-probe/sdk/Cargo.lock",
    "tools/vita-interpreter-probe/sdk/build_cpu.py",
    "tools/vita-interpreter-probe/sdk/isolate_core.py",
    "tools/vita-interpreter-probe/sdk/build-native-core.sh",
    "tools/vita-interpreter-probe/sdk/build-native-ffmpeg.sh",
    "tools/vita-interpreter-probe/sdk/vita-ps5.cmake",
    "tools/vita-interpreter-probe/sdk/check-vita-pie.py",
    "third_party/libretro/libretro.h",
    "tools/ffmpeg-ps5-cc.sh",
    "tools/retro_common_symbols.py",
    "tools/ps5.cmake",
    "tools/unwind.ld",
)
CONFIGURE = {
    "BUILD_LIBRETRO": "ON",
    "VITA3K_ENABLE_NIGHTSHADE_INTERPRETER": "ON",
    "VITA3K_NIGHTSHADE_PS5_STATIC": "ON",
}
EXPORTS = {"vita3k_retro_" + name for name in (
    "api_version", "init", "deinit", "get_system_info", "get_system_av_info",
    "set_environment", "set_video_refresh", "set_audio_sample", "set_audio_sample_batch",
    "set_input_poll", "set_input_state", "set_controller_port_device", "reset", "run",
    "serialize_size", "serialize", "unserialize", "cheat_reset", "cheat_set",
    "load_game", "load_game_special", "unload_game", "get_region",
    "get_memory_data", "get_memory_size",
)}
RUNTIMES = {"libSceLibcInternal.sprx", "libkernel.sprx"}
SDK_PROVIDERS = RUNTIMES | {"libSceVideoOut.sprx", "libSceSystemService.sprx",
                            "libSceNet.sprx", "libSceAgc.sprx", "libSceAgcDriver.sprx"}
INTERPRETER_ENTRY = "nightshade_vita_cpu_run_v2"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def regular(path):
    require(path.is_file() and not path.is_symlink(), f"Expected a regular file at {path}")
    return path


def capture(*command):
    return subprocess.check_output(command, text=True, env={**os.environ, "LC_ALL": "C"})


def symbol_types(path, nm, *options):
    symbols = capture(nm, "--defined-only", "--format=posix", *options, path)
    return {fields[0]: fields[1] for line in symbols.splitlines()
            if len(fields := line.split()) >= 2 and len(fields[1]) == 1}


def elf_header(path, readelf, kind, *options):
    header = capture(readelf, "--file-header", "--wide", *options, path)
    require("ELF64" in header and "little endian" in header
            and re.search(r"Machine:\s+Advanced Micro Devices X86-64", header)
            and re.search(rf"Type:\s+{kind}\b", header),
            f"Unexpected ELF type or architecture for {path.name}")
    return header


def audit(core, probe, nm, readelf):
    elf_header(core, readelf, "REL")
    expected = dict.fromkeys(EXPORTS, "T")
    require(symbol_types(core, nm, "--extern-only") == expected,
            "The isolated Vita3K object must export exactly the 25 libretro functions.")
    require(symbol_types(core, nm).get(INTERPRETER_ENTRY) in {"T", "t"},
            "The isolated Vita3K object has no linked Nightshade interpreter.")

    elf = elf_header(probe, readelf, "DYN", "--program-headers", "--dynamic")
    require(re.search(r"\(FLAGS_1\)\s+PIE\b", elf), "The SDK link probe must be a PIE.")
    rows = [line.split() for line in elf.splitlines() if line.split()]
    load_flags = ["".join(row[6:-1]) for row in rows if row[0] == "LOAD"]
    require(load_flags == ["RE", "R", "RW", "RW"],
            "The SDK link probe has unexpected load segment permissions.")
    require(not any(row[0] == "INTERP" or (row[0] == "GNU_STACK" and "E" in row[6:-1]) for row in rows),
            "The SDK link probe requests a program interpreter or executable stack.")
    needed = set(re.findall(r"\(NEEDED\).*\[([^\]]+)\]", elf))
    require(RUNTIMES <= needed <= SDK_PROVIDERS, "The SDK link probe uses unexpected runtime libraries.")

    linked = symbol_types(probe, nm)
    require(all(linked.get(name) in {"T", "t"} for name in EXPORTS | {INTERPRETER_ENTRY}),
            "The SDK link probe did not retain all Vita3K functions and the Nightshade interpreter.")
    require("nightshade_vita_link_functions" in linked and linked.get("main") in {"T", "t"},
            "The SDK link probe lacks its typed libretro function table or entry point.")


def expected_receipt(core, probe):
    body = {
        "schema": 1,
        "core": "vita3k",
        "platform": "ps5",
        "target": "x86_64-sie-ps5",
        "cpu_backend": "nightshade_interpreter",
        "interpreter_target": "x86_64-unknown-freebsd",
        "source_revision": VITA_PIN,
        "interpreter_revision": INTERPRETER_PIN,
        "configure": CONFIGURE,
        "runtime_verified": False,
        "build_inputs": {name: digest(regular(ROOT / name)) for name in INPUTS},
        "native_object_sha256": digest(regular(core)),
        "link_probe_sha256": digest(regular(probe)),
    }
    identity_digest = hashlib.sha256(json.dumps(body, sort_keys=True).encode("utf-8")).hexdigest()
    return {**body, "build_identity": f"{VITA_PIN}+{identity_digest[:16]}"}


def unique_keys(items):
    result = dict(items)
    require(len(items) == len(result), "The build receipt repeats a JSON field.")
    return result


def verify(bundle, nm="llvm-nm-18", readelf="llvm-readelf-18"):
    receipt_path = regular(bundle / RECEIPT)
    require(receipt_path.stat().st_size <= 65536, "The build receipt is too large.")
    receipt = json.loads(receipt_path.read_text(), object_pairs_hook=unique_keys)
    require(isinstance(receipt, dict) and type(receipt.get("schema")) is int
            and receipt.get("runtime_verified") is False, "Invalid build receipt metadata.")
    core, probe = bundle / CORE, bundle / PROBE
    expected = expected_receipt(core, probe)
    require(receipt == expected, "The Vita receipt does not match the pinned build inputs and artifacts.")
    audit(core, probe, nm, readelf)
    return expected["build_identity"]


def check_origin(args, core_sha):
    require(capture("git", "-C", args.vita_source, "rev-parse", "--verify", "HEAD").strip() == VITA_PIN,
            "The Vita3K checkout must be at the pinned revision.")
    require(capture("git", "-C", args.interpreter_source, "rev-parse", "--verify", "HEAD").strip() == INTERPRETER_PIN,
            "The interpreter checkout must be at the pinned revision.")
    overlay = TOOLS / "vita-interpreter-probe/vita3k"
    capture("git", "-C", args.vita_source, "apply", "--reverse", "--check", "--unidiff-zero",
            overlay / "vita3k-runtime.patch")
    capture("git", "-C", args.vita_source / "external/cubeb", "apply", "--reverse", "--check",
            overlay / "cubeb-ps5.patch")
    cache = regular(args.build_dir / "CMakeCache.txt").read_text().splitlines()
    require(all(f"{name}:BOOL={value}" in cache for name, value in CONFIGURE.items()),
            "The Vita3K build was not configured for PS5 static libretro with the interpreter.")
    require(f"CMAKE_HOME_DIRECTORY:INTERNAL={args.vita_source.resolve()}" in cache,
            "The CMake build does not belong to the supplied Vita3K checkout.")

    lines = regular(args.link_audit / "inputs.sha256").read_text().splitlines()
    matches = [line[:64] for line in lines
               if re.fullmatch(r"[0-9a-f]{64}  .+", line)
               and Path(line[66:]).name == args.native_object.name]
    require(matches == [core_sha], "The SDK link audit does not name this exact isolated Vita3K object.")


def record(args):
    require(not args.bundle.exists() and not args.bundle.is_symlink(), "Give a new bundle directory.")
    core = regular(args.native_object)
    probe = regular(args.link_audit / PROBE)
    receipt = expected_receipt(core, probe)
    check_origin(args, receipt["native_object_sha256"])
    with tempfile.TemporaryDirectory(prefix=".vita-receipt-", dir=args.bundle.parent) as temporary:
        bundle = Path(temporary) / "bundle"
        bundle.mkdir()
        shutil.copyfile(core, bundle / CORE)
        shutil.copyfile(probe, bundle / PROBE)
        (bundle / RECEIPT).write_text(json.dumps(receipt, indent=2, sort_keys=True) + "\n")
        identity = verify(bundle, args.nm, args.readelf)
        bundle.rename(args.bundle)
    return identity


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("bundle", type=Path, help="Vita PS5 SDK artifact bundle directory")
    common.add_argument("--nm", default="llvm-nm-18")
    common.add_argument("--readelf", default="llvm-readelf-18")
    commands.add_parser("verify", parents=[common])
    command = commands.add_parser("record", parents=[common])
    command.add_argument("--vita-source", required=True, type=Path)
    command.add_argument("--interpreter-source", required=True, type=Path)
    command.add_argument("--build-dir", required=True, type=Path)
    command.add_argument("--native-object", required=True, type=Path)
    command.add_argument("--link-audit", required=True, type=Path,
                         help="the full SDK link audit directory from the real isolated core")
    args = parser.parse_args()
    try:
        identity = (record(args) if args.command == "record"
                    else verify(args.bundle, args.nm, args.readelf))
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        raise SystemExit(f"Vita SDK: {error}") from None
    print(identity)


if __name__ == "__main__":
    main()
