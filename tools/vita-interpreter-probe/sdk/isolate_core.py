#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Package a built Vita3K core as one symbol-isolated libretro object."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from retro_common_symbols import common_symbols, isolate_static_core
from retro_source import digest


def ninja_inputs(build, target):
    if target.suffix == ".a":
        output = subprocess.check_output(
            ["ninja", "-C", build, "-t", "inputs", target], text=True
        )
        return [build / target], [build / line for line in output.splitlines()
                                 if Path(line).suffix == ".a" and Path(line) != target]

    output = subprocess.check_output(["ninja", "-C", build, "-t", "query", target], text=True)
    objects, libraries = [], []
    for line in output.splitlines()[2:]:
        if line == "  outputs:":
            break
        if not line.startswith("    ") or line.startswith("    || "):
            continue
        path = build / line.strip().removeprefix("| ")
        if path.suffix == ".o":
            objects.append(path)
        elif path.suffix == ".a":
            libraries.append(path)
    return objects, libraries


def libretro_entry_points(objects, nm):
    output = subprocess.check_output([nm, "--defined-only", "--extern-only", *objects], text=True)
    exports = {line.split()[-1] for line in output.splitlines() if line.split()
               and line.split()[-1].startswith("retro_")}
    if len(exports) != 25 or not {"retro_api_version", "retro_load_game", "retro_run"} <= exports:
        raise SystemExit("The Vita core does not expose the expected libretro interface.")
    return sorted(exports)


def allocate_ps5_openssl_common(reachable, work, linker, nm):
    name = "OPENSSL_ia32cap_P"
    common = common_symbols([reachable], nm)
    if not common:
        return reachable
    if common != [(str(reachable), name)]:
        raise SystemExit("The PS5 Vita core has unexpected common symbols: " + repr(common))
    table = subprocess.check_output(["llvm-readelf-18", "--symbols", "--wide", reachable], text=True)
    matches = re.findall(r"^\s*\d+:\s+([0-9a-f]+)\s+(\d+)\s+OBJECT\s+GLOBAL\s+HIDDEN\s+COM\s+"
                         + name + r"$", table, re.M)
    if len(matches) != 1:
        raise SystemExit("Could not read OpenSSL's common storage size and alignment.")
    alignment = int(matches[0][0], 16)
    size = int(matches[0][1])
    if size <= 0 or alignment <= 0 or alignment & (alignment - 1):
        raise SystemExit("OpenSSL's common storage has an invalid size or alignment.")
    # LLD's partial link leaves COMMON unallocated. Give the existing OpenSSL
    # capability array its ELF-declared storage before making it core-local.
    source = work / "openssl-capabilities.S"
    storage = work / "openssl-capabilities.o"
    allocated = work / "vita3k-allocated.o"
    source.write_text(f'''.section .bss.{name},"aw",@nobits
.balign {alignment}
.globl {name}
.hidden {name}
.type {name}, @object
{name}:
.zero {size}
.size {name}, .-{name}
.section .note.GNU-stack,"",@progbits
''')
    subprocess.run(["clang-18", "--target=x86_64-sie-ps5", "-c", source, "-o", storage], check=True)
    subprocess.run([linker, "-r", reachable, storage, "-o", allocated], check=True)
    return allocated


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="Vita3K CMake/Ninja build directory")
    parser.add_argument("output", type=Path, help="new directory for the isolated core object")
    parser.add_argument("--target", type=Path, default=Path("lib/vita3k_libretro.so"),
                        help="Vita3K .so or .a target path relative to the build directory")
    parser.add_argument("--archive", type=Path, action="append", default=[],
                        help="additional static dependency, if the target graph does not list it")
    parser.add_argument("--linker", default="ld.lld")
    parser.add_argument("--nm", default="llvm-nm")
    parser.add_argument("--objcopy", default="llvm-objcopy")
    parser.add_argument("--ps5-openssl-common", action="store_true",
                        help="allocate the PS5 OpenSSL capability array before symbol isolation")
    args = parser.parse_args()
    build = args.build.resolve()
    if not (build / "build.ninja").is_file() or not (build / args.target).is_file():
        parser.error("Build the Vita3K libretro target first.")
    if args.target.is_absolute() or args.target.suffix not in {".a", ".so"}:
        parser.error("Give a Vita3K target path relative to its Ninja build.")
    if args.output.exists():
        parser.error("Give a new output directory.")

    objects, libraries = ninja_inputs(build, args.target)
    libraries = list(dict.fromkeys(path.resolve() for path in libraries + args.archive))
    if not objects or any(not path.is_file() for path in objects + libraries):
        raise SystemExit("The Vita3K build's object or archive inputs are incomplete.")
    roots = libretro_entry_points(objects, args.nm)

    with tempfile.TemporaryDirectory(prefix="nightshade-vita-isolate-") as temporary:
        work = Path(temporary)
        reachable = work / "vita3k-reachable.o"
        subprocess.run([args.linker, "-r", "--gc-sections",
                        *("--undefined=" + name for name in roots), *objects,
                        "--start-group", *libraries, "--end-group", "-o", reachable], check=True)
        if args.ps5_openssl_common:
            reachable = allocate_ps5_openssl_common(reachable, work, args.linker, args.nm)
        isolated = isolate_static_core("vita3k", [reachable], work,
                                       lld=args.linker, nm=args.nm, objcopy=args.objcopy)
        args.output.mkdir()
        artifact = args.output / isolated.name
        shutil.copyfile(isolated, artifact)
        shutil.copyfile(work / "public-symbols.txt", args.output / "libretro-symbols.txt")
    print(f"{artifact} ({len(roots)} libretro entries) SHA-256 {digest(artifact)}")


if __name__ == "__main__":
    main()
