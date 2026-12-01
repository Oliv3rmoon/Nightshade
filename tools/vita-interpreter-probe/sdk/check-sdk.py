#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Cross-link the interpreter probe against the native PS5 SDK."""
import argparse
from pathlib import Path
import platform
import shutil
import tempfile

from build_cpu import PS5_TARGET, ROOT, build_cpu, extract_git_archive, prepare, run
VITA3K_PIN = "5ca83a84d636d7f35ea5091763d18e11af914d4d"
EXPECTED_IMPORTS = {
    "__stack_chk_fail", "__stack_chk_guard", "abort", "memcpy", "memset", "sqrt", "sqrtf",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("interpreter", type=Path, help="local Git checkout containing the pinned interpreter")
    parser.add_argument("sdk", type=Path, help="PS5 SDK target sysroot containing include/ and lib/")
    parser.add_argument("--rust-sysroot", type=Path, help="alternate Rust sysroot with the FreeBSD target libraries")
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--linker", default="ld.lld")
    parser.add_argument("--archiver", default="llvm-ar")
    parser.add_argument("--nm", default="llvm-nm")
    parser.add_argument("--readelf", default="llvm-readelf")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--vita3k", type=Path, help="also exercise the C++ bridge with the pinned Vita3K headers")
    parser.add_argument("--cxx", default="clang++")
    parser.add_argument("--fmt-include", type=Path, help="include path for the Vita3K headers' fmt dependency")
    parser.add_argument("--run-host", action="store_true", help="also run the same archive on Linux x86_64")
    args = parser.parse_args()
    if args.run_host and (platform.system(), platform.machine()) != ("Linux", "x86_64"):
        parser.error("--run-host requires Linux x86_64.")
    if not (args.sdk / "lib/libSceLibcInternal.so").is_file():
        parser.error("Give the SDK target sysroot that contains lib/libSceLibcInternal.so.")

    if args.vita3k is not None:
        revision = run("git", "-C", args.vita3k, "rev-parse", "HEAD", capture=True).strip()
        if revision != VITA3K_PIN:
            parser.error("The C++ bridge requires Vita3K source at " + VITA3K_PIN)

    with tempfile.TemporaryDirectory(prefix="nightshade-vita-sdk-") as temporary:
        build = Path(temporary)
        prepare(args.interpreter, build)
        shutil.copyfile(ROOT / "driver.c", build / "driver.c")
        library = build_cpu(build, PS5_TARGET, args.rust_sysroot, args.offline,
                            linker=args.linker, archiver=args.archiver)
        driver = build / "driver.o"
        run(args.clang, "--target=x86_64-sie-ps5", "--sysroot", args.sdk.resolve(), "-std=c11",
            "-Wall", "-Wextra", "-Werror", "-fPIC", "-c", build / "driver.c", "-o", driver)
        combined = build / "combined.o"
        run(args.linker, "-r", driver, library, "-o", combined)
        output = run(args.nm, "--undefined-only", combined, capture=True)
        imports = {line.split()[-1] for line in output.splitlines() if line.strip()}
        unexpected = imports - EXPECTED_IMPORTS
        if unexpected:
            raise SystemExit("Unexpected core imports: " + ", ".join(sorted(unexpected)))
        print("Core relocation imports: " + ", ".join(sorted(imports)), flush=True)

        elf = build / "probe.so"
        run(args.linker, "-shared", "-z", "defs", "-z", "noexecstack", "--as-needed",
            driver, library, "-L" + str(args.sdk.resolve() / "lib"),
            "-lc", "-lSceLibcInternal", "-lkernel", "-o", elf)
        header = run(args.readelf, "--file-header", "--wide", "--program-headers", "--dynamic",
                     elf, capture=True)
        stack = next((line for line in header.splitlines() if "GNU_STACK" in line), "")
        if "ELF64" not in header or "Advanced Micro Devices X86-64" not in header or not stack:
            raise SystemExit("The SDK link did not produce the expected x86_64 ELF with a stack header.")
        if "E" in "".join(stack.split()[6:-1]):
            raise SystemExit("The SDK link produced an executable stack.")
        if "libSceLibcInternal.sprx" not in header:
            raise SystemExit("The SDK libc dependency is missing from the link.")
        print("PASS: x86_64 SDK link resolved all imports and produced a non-executable stack.", flush=True)

        if args.run_host:
            host = build / "host"
            run(args.clang, "-std=c11", "-Wall", "-Wextra", "-Werror",
                "-DNIGHTSHADE_SDK_PROBE_HOST", build / "driver.c", library, "-lm", "-o", host)
            run(host)

        if args.vita3k is not None:
            host_library = build_cpu(build, offline=args.offline)
            harness = build / "bridge-check"
            vita3k = build / "vita3k-source"
            include_paths = [f"vita3k/{module}/include" for module in ("cpu", "mem", "util")]
            extract_git_archive(args.vita3k, VITA3K_PIN, vita3k, *include_paths)
            includes = ["-I" + str(vita3k / path) for path in include_paths]
            if args.fmt_include is not None:
                includes += ["-isystem", args.fmt_include.resolve()]
            run(args.cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                "-fno-omit-frame-pointer", *includes, ROOT / "bridge_check.cpp", host_library, "-o", harness)
            run(harness)


if __name__ == "__main__":
    main()
