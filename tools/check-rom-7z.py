#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the classic ROM 7z reader with freshly generated synthetic archives."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from retro_host_archive import archive_objects


def make_fixtures(archiver, work):
    source = work / "source"
    fixtures = work / "archives"
    fixtures.mkdir()
    for folder in ("library", "__MACOSX", "many"):
        (source / folder).mkdir(parents=True)
    rom = Path("library/Ångström🧩.GBA")
    notes = "00-notes.txt"
    other = "other.gba"
    metadata = "__MACOSX/._notes.gba"
    (source / rom).write_bytes(b"NIGHTSHADE-7Z-SYNTHETIC-ROM-v1")
    (source / notes).write_bytes(b"Nightshade synthetic archive fixture notes\n")
    (source / other).write_bytes(b"NIGHTSHADE-7Z-ADDITIONAL-ROM-v1")
    (source / metadata).write_bytes(b"AppleDouble stand-in")

    def pack(name, *members, options=()):
        output = fixtures / (name + ".7z")
        subprocess.run([archiver, "a", "-t7z", "-bso0", "-bsp0", *options, output, *members],
                       cwd=source, check=True)

    lzma2 = "-m0=LZMA2"
    pack("good-solid", notes, rom, metadata, options=(lzma2, "-ms=on"))
    pack("good-separate", notes, rom, options=(lzma2, "-ms=off"))
    pack("stored", rom, options=("-mx=0",))
    pack("duplicate", rom, other, options=(lzma2,))
    pack("encrypted-header", other, options=(lzma2, "-pSyntheticFixture", "-mhe=on"))
    pack("encrypted-data", other, options=(lzma2, "-pSyntheticFixture", "-mhe=off"))
    pack("absolute", source / other, options=(lzma2, "-spf"))
    (source / "link.gba").symlink_to(other)
    pack("symlink", "link.gba", options=(lzma2, "-snl"))

    for index in range(256):
        (source / "many" / f"note{index}").touch()
    pack("too-many", "many", other, options=(lzma2,))

    # One large sparse file and a small ROM in the same solid block. Fast
    # compression would split the files without the explicit block size.
    with (source / "large.bin").open("wb") as large:
        large.truncate(129 << 20)
    pack("large-solid", "large.bin", other, options=(lzma2, "-mx=1", "-ms=256m", "-mqs=off", "-mmt=1"))
    return fixtures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seven-zip", default=os.environ.get("SEVEN_ZIP"),
                        help="7zz or 7z executable (also set with SEVEN_ZIP)")
    args = parser.parse_args()
    executable = shutil.which(args.seven_zip) if args.seven_zip else shutil.which("7zz") or shutil.which("7z")
    if not executable:
        if args.seven_zip:
            parser.error("the requested 7z executable was not found or is not executable")
        print("7z ROM check skipped: install 7zz or 7z to generate the fixtures")
        return

    root = Path(__file__).resolve().parents[1]
    with tempfile.TemporaryDirectory(prefix="nightshade-rom-7z-") as temp:
        work = Path(temp)
        fixtures = make_fixtures(Path(executable).resolve(), work)
        binary = work / "check"
        sources = [root / "headless/systems" / name for name in ("rom_7z.cpp", "rom_7z_check.cpp")]
        flags = [os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
                 "-I" + str(root / "third_party")]
        test_env = os.environ.copy()
        if os.environ.get("SYSTEMS_SANITIZE") == "1":
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
            ubsan = test_env.get("UBSAN_OPTIONS", "")
            test_env["UBSAN_OPTIONS"] = ":".join(filter(None, (ubsan, "halt_on_error=1")))
        subprocess.run([*flags, *sources, *archive_objects(root, work, zip=False), "-o", binary], check=True)
        subprocess.run([binary, fixtures], env=test_env, check=True)


if __name__ == "__main__":
    main()
