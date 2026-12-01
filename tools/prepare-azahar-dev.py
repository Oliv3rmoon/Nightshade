#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stage the exact experimental Azahar source closure outside release builds."""
import argparse
from pathlib import Path
import json
import os
import shutil
import subprocess
import tarfile
import tempfile

from retro_source import digest, prepare


ROOT = Path(__file__).resolve().parents[1]
LOCK = ROOT / "tools/retro-azahar-dev.json"


def acquire(pin, name, checkout, cache, component_receipts):
    archive, source = prepare(pin, checkout, cache / "archives" / name)
    component_receipts[name] = {**pin, "source_archive_sha256": digest(archive)}
    return source


def copy_source(source, destination):
    shutil.copytree(source, destination, symlinks=True, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns(".nightshade-revision"))


def archive_tree(source, output):
    def normalized(entry):
        entry.uid = entry.gid = entry.mtime = 0
        entry.uname = entry.gname = ""
        entry.mode = 0o755 if entry.isdir() or entry.mode & 0o111 else 0o644
        return entry

    with tarfile.open(output, "w", format=tarfile.PAX_FORMAT) as archive:
        archive.add(source, arcname="source", filter=normalized)


def stage(args):
    lock = json.loads(LOCK.read_text())
    patch = ROOT / lock["patch"]["path"]
    if digest(patch) != lock["patch"]["sha256"]:
        raise SystemExit("The Azahar development patch differs from its lock.")
    for path, expected in lock["headers"].items():
        if digest(ROOT / path) != expected:
            raise SystemExit("An Azahar development header differs from its lock: " + path)

    output, cache = args.output.resolve(), args.cache.resolve()
    if output.exists() or output.is_symlink():
        raise SystemExit("Choose a new output directory: " + str(output))
    output.parent.mkdir(parents=True, exist_ok=True)
    components = {}
    upstream = args.checkout or cache / "checkouts" / "azahar"
    pristine = acquire(lock["source"], "azahar", upstream, cache, components)

    with tempfile.TemporaryDirectory(prefix="azahar-stage-", dir=output.parent) as temporary:
        result = Path(temporary) / "closure"
        source = result / "source"
        copy_source(pristine, source)
        for relative, pin in sorted(lock["gitlinks"].items()):
            path = Path(relative)
            if path.is_absolute() or ".." in path.parts:
                raise SystemExit("Invalid Azahar dependency path: " + relative)
            link = subprocess.check_output(
                ["git", "-C", str(upstream), "ls-tree", lock["source"]["revision"], "--", relative],
                text=True).strip()
            if link != f"160000 commit {pin['revision']}\t{relative}":
                raise SystemExit("Dependency differs from the upstream gitlink: " + relative)
            name = path.name.lower()
            checkout = upstream / path if args.checkout else cache / "checkouts" / name
            snapshot = acquire(pin, name, checkout, cache, components)
            copy_source(snapshot, source / path)

        robin = args.robin_map_checkout or cache / "checkouts" / "robin-map"
        snapshot = acquire(lock["robin_map"], "robin-map", robin, cache, components)
        copy_source(snapshot, source / ".nightshade-dependencies" / "robin-map")
        environment = dict(os.environ, GIT_CEILING_DIRECTORIES=str(result))
        subprocess.run(["git", "apply", "--whitespace=error-all", str(patch)],
                       cwd=source, check=True, env=environment)

        headers = source / ".nightshade-headers"
        headers.mkdir()
        for path in lock["headers"]:
            shutil.copyfile(ROOT / path, headers / Path(path).name)
        archive = result / "source.tar"
        archive_tree(source, archive)
        receipt = {
            "scope": "experimental 3DSX homebrew development",
            "source_lock_sha256": digest(LOCK),
            "source_archive_sha256": digest(archive),
            "components": components,
        }
        (result / "source-receipt.json").write_text(json.dumps(receipt, indent=2, sort_keys=True) + "\n")
        result.rename(output)
    print(output / "source-receipt.json")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--cache", type=Path, required=True, help="shallow checkouts and verified source archives")
    parser.add_argument("--checkout", type=Path, help="reuse the exact Azahar checkout and its initialized gitlinks")
    parser.add_argument("--robin-map-checkout", type=Path, help="reuse the exact robin-map checkout")
    stage(parser.parse_args())


if __name__ == "__main__":
    main()
