#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the pinned portable Vita CPU bridge and export its C headers."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent
PIN = "c3df30cc84f64c618f0fef234b1792c8d2bafa8a"
PS5_TARGET = "x86_64-unknown-freebsd"
LINUX_TARGET = "x86_64-unknown-linux-gnu"
ARCHIVE = "libnightshade_vita_sdk_probe.a"


def run(*args, cwd=None, env=None, capture=False):
    return subprocess.run(args, cwd=cwd, env=env, check=True, text=True,
                          stdout=subprocess.PIPE if capture else None).stdout


def extract_git_archive(checkout, revision, destination, *paths):
    destination.mkdir()
    archive = destination.parent / f"{destination.name}.tar"
    with archive.open("wb") as output:
        subprocess.run(["git", "-C", checkout, "archive", revision, *paths], stdout=output, check=True)
    run("tar", "-xf", archive, "-C", destination)
    archive.unlink()


def prepare(interpreter, build):
    source = build / "interpreter"
    extract_git_archive(interpreter, PIN, source)
    run("git", "apply", "--unidiff-zero", ROOT / "touchhle-freestanding.patch", cwd=source)
    run("git", "apply", ROOT.parent / "patches/touchhle-ripple-lights-neon.patch", cwd=source)
    run("git", "apply", "--unidiff-zero", ROOT / "touchhle-runtime.patch", cwd=source)
    for name in ("Cargo.toml", "Cargo.lock", "vita_cpu_bridge.h"):
        shutil.copyfile(ROOT / name, build / name)
    shutil.copytree(ROOT / "src", build / "src")


def build_cpu(build, target=None, sysroot=None, offline=False):
    target_path = build / ("cross-target" if target else "host-target")
    env = os.environ.copy()
    env["CARGO_TARGET_DIR"] = str(target_path)
    cargo = ["cargo", "build", "--locked", "--release"]
    if target:
        cargo += ["--target", target]
    if sysroot is not None:
        env["CARGO_ENCODED_RUSTFLAGS"] = "--sysroot\x1f" + str(sysroot.resolve())
    if offline:
        cargo.append("--offline")
    run(*cargo, cwd=build, env=env)
    return (target_path / target if target else target_path) / "release" / ARCHIVE


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("interpreter", type=Path, help="Git checkout containing the pinned interpreter")
    parser.add_argument("output", type=Path, help="new directory for the bridge archive and header")
    parser.add_argument("--target", choices=(LINUX_TARGET, PS5_TARGET))
    parser.add_argument("--rust-sysroot", type=Path)
    parser.add_argument("--offline", action="store_true")
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Give a new output directory.")
    with tempfile.TemporaryDirectory(prefix="nightshade-vita-cpu-") as temporary:
        build = Path(temporary)
        prepare(args.interpreter, build)
        library = build_cpu(build, args.target, args.rust_sysroot, args.offline)
        args.output.mkdir()
        shutil.copyfile(library, args.output / ARCHIVE)
        shutil.copyfile(build / "vita_cpu_bridge.h", args.output / "vita_cpu_bridge.h")


if __name__ == "__main__":
    main()
