#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the original iQue controller guest against a pinned ares machine model."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import platform
import subprocess
import sys
import tarfile
import tempfile


ARES_COMMIT = "9afe45c7ab28ae0f29489c3cb249308e72887240"
ARES_SHA256 = "757b730262b4362685f08e33afbd3f373ee039fba177414060ce6ca406b78e39"
DIAGNOSTIC = Path(__file__).resolve().parent / "ique-diagnostic"
N64_COMPONENTS = (
    "memory", "system", "cartridge", "cic", "controller", "dd", "mi", "vi", "ai", "pi",
    "pif", "ri", "si", "rdram", "cpu", "rsp", "rdp", "virage", "nand", "aes", "usb",
)


def run(command, *, timeout=None):
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, timeout=timeout)
    if result.returncode:
        raise RuntimeError(f"{command[0]} exited with status {result.returncode}\n{result.stdout}")
    return result.stdout


def check_controller(archive, work):
    with archive.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != ARES_SHA256:
            raise ValueError(f"source archive does not match ares revision {ARES_COMMIT}")
        source.seek(0)
        with tarfile.open(fileobj=source) as tar:
            tar.extractall(work, filter="data")

    ares = work / f"ares-{ARES_COMMIT}"
    thirdparty = ares / "thirdparty"
    cc = os.environ.get("CC", "clang")
    cxx = os.environ.get("CXX", "clang++")
    objcopy = os.environ.get("LLVM_OBJCOPY", "llvm-objcopy")
    arch_flags = ["-arch", "x86_64"] if sys.platform == "darwin" else []
    platform_libraries = ["-framework", "CoreFoundation"] if sys.platform == "darwin" else []
    includes = (ares, ares / "ares", thirdparty, thirdparty / "libchdr/include",
                thirdparty / "sljit/sljit_src")
    flags = [*arch_flags, "-O1", "-msse4.2", "-maes", "-DCORE_N64", "-DBUILD_LOCAL"]
    for path in includes:
        flags.extend(("-I", str(path)))

    sources = [ares / "nall/nall.cpp", ares / "ares/ares/ares.cpp",
               ares / "ares/ares/memory/fixed-allocator.cpp",
               ares / "ares/component/processor/sm5k/sm5k.cpp",
               thirdparty / "sljit/sljit_src/sljitLir.c", thirdparty / "sljitAllocator.cpp"]
    sources.extend(ares / f"ares/n64/{name}/{name}.cpp" for name in N64_COMPONENTS)
    sources.append(DIAGNOSTIC / "controller-probe.cpp")

    def compile_source(source):
        obj = work / f"{source.stem}.o"
        # The pinned nall CHD header uses std::sscanf without including cstdio.
        compiler = [cc, "-std=c11"] if source.suffix == ".c" else [cxx, "-std=c++17", "-include", "cstdio"]
        run([*compiler, *flags, "-c", source, "-o", obj])
        return obj

    run([cc, "--target=mips-unknown-elf", "-march=mips3", "-mabi=32",
         "-c", DIAGNOSTIC / "controller-poll.S", "-o", work / "guest.o"])
    run([objcopy, "-O", "binary", "--only-section=.text", work / "guest.o", work / "guest.bin"])
    with ThreadPoolExecutor(max_workers=min(6, os.cpu_count() or 1)) as pool:
        objects = list(pool.map(compile_source, sources))
    run([cxx, *arch_flags, *objects, "-pthread", *platform_libraries, "-o", work / "probe"])
    print(run([work / "probe", work / "guest.bin"], timeout=30), end="")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ares_archive", type=Path,
                        help=f"GitHub source archive for ares revision {ARES_COMMIT}")
    args = parser.parse_args()
    if sys.platform != "darwin" and not (sys.platform == "linux" and platform.machine() == "x86_64"):
        parser.error("the pinned model requires x86-64 macOS or Linux, or Rosetta on Apple Silicon")
    try:
        with tempfile.TemporaryDirectory(prefix="nightshade-ique-") as temp:
            check_controller(args.ares_archive, Path(temp))
    except (OSError, RuntimeError, ValueError, tarfile.TarError, subprocess.TimeoutExpired) as error:
        sys.exit(f"iQue controller diagnostic: {error}")


if __name__ == "__main__":
    main()
