#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Apply the NEON candidate to the pinned source and test its host behavior."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

probe = Path(__file__).resolve().parent
sys.path.insert(0, str(probe.parent))
from retro_source import digest, prepare


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, help="Use a local checkout at the pinned commit")
    parser.add_argument("--elf", type=Path, help="Run the original optimized Ripple Lights VitaSDK ELF")
    parser.add_argument("--symbols", type=Path, help="Symbol map from arm-vita-eabi-nm -n on that ELF")
    parser.add_argument("--readback", type=Path, help="Directory for the three verified framebuffer readbacks")
    args = parser.parse_args()
    if args.source and not args.source.is_dir():
        parser.error("--source must be an existing Git checkout")
    fixture = (args.elf, args.symbols, args.readback)
    if any(fixture) and not all(fixture):
        parser.error("Use --elf, --symbols, and --readback together")
    if args.elf and not (args.elf.is_file() and args.symbols.is_file()):
        parser.error("--elf and --symbols must be existing files")
    manifest = (probe / "Cargo.toml").read_text()
    dependency = re.search(
        r'^touchhle-arm-interpreter = \{ git = "([^"]+)", rev = "([0-9a-f]{40})", default-features = false \}$',
        manifest, re.M,
    )
    if dependency is None:
        raise SystemExit("The host probe must specify a pinned interpreter Git dependency")
    repository, revision = dependency.groups()
    pin = {"repository": repository, "revision": revision}
    patch = probe / "patches/touchhle-ripple-lights-neon.patch"

    with tempfile.TemporaryDirectory(prefix="nightshade-vita-neon-") as work:
        work = Path(work).resolve()
        _, source = prepare(pin, args.source or work / "checkout", work / "inputs")
        env = dict(os.environ, GIT_CEILING_DIRECTORIES=str(work))
        subprocess.run(["git", "apply", "--whitespace=error-all", str(patch)], cwd=source, env=env, check=True)

        staged = work / "probe"
        (staged / "tests").mkdir(parents=True)
        for name in ("probe.rs", "ripple_lights_host.rs"):
            shutil.copyfile(probe / name, staged / name)
        for name in ("nightshade_neon.rs", "nightshade_neon_permute.rs"):
            shutil.copyfile(source / "tests" / name, staged / "tests" / name)
        local_dep = 'touchhle-arm-interpreter = { path = "../inputs/source", default-features = false }'
        manifest = manifest[:dependency.start()] + local_dep + manifest[dependency.end():]
        lock = (probe / "Cargo.lock").read_text()
        git_source = f'source = "git+{repository}?rev={revision}#{revision}"\n'
        if lock.count(git_source) != 1:
            raise SystemExit("The host probe manifest and lockfile must refer to the same upstream pin")
        (staged / "Cargo.toml").write_text(manifest)
        # A local source has no Git source entry. Retain every registry version and checksum.
        (staged / "Cargo.lock").write_text(lock.replace(git_source, ""))
        print(f"Interpreter {revision} with NEON patch SHA-256 {digest(patch)}", flush=True)
        subprocess.run(["cargo", "test", "--locked", "--release"], cwd=staged, env=env, check=True)
        if args.elf:
            args.readback.mkdir(parents=True, exist_ok=True)
            print(f"Ripple Lights ELF SHA-256 {digest(args.elf)}", flush=True)
            subprocess.run(["cargo", "run", "--locked", "--release", "--example", "ripple_lights_host", "--",
                            *(str(path.resolve()) for path in fixture)], cwd=staged, env=env, check=True)


if __name__ == "__main__":
    main()
