#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Inspect an ordinary PS5 SDK link. The probe entry point never runs libretro or GL."""
from pathlib import Path
import argparse
import hashlib
import re
import shlex
import subprocess

ABI = (
    "api_version", "init", "deinit", "get_system_info", "get_system_av_info",
    "set_environment", "set_video_refresh", "set_audio_sample", "set_audio_sample_batch",
    "set_input_poll", "set_input_state", "set_controller_port_device", "reset", "run",
    "serialize_size", "serialize", "unserialize", "cheat_reset", "cheat_set",
    "load_game", "load_game_special", "unload_game", "get_region", "get_memory_data",
    "get_memory_size",
)
PREFIX = "vita3k_retro_"
SDK_GL_SHA256 = "7fd5d7a1beb7bf5af42e6a6936b88b1266cba3f224d3a60c3a6a09285e339ae1"
RUNTIMES = ("libSceLibcInternal.so", "libkernel.so", "libSceVideoOut.so",
            "libSceSystemService.so", "libSceNet.so")
CXX_ARCHIVES = ("libc++.a", "libc++abi.a", "libunwind.a", "libc.a")
GRAPHICS_DSOS = ("libSceAgc.so", "libSceAgcDriver.so")

def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()

def capture(*cmd):
    return subprocess.check_output(cmd, text=True)

def record(output, transcript, *cmd):
    with transcript.open("a") as log:
        log.write(shlex.join(map(str, cmd)) + "\n")
    with output.open("w") as result:
        proc = subprocess.run(cmd, stdout=result, stderr=subprocess.STDOUT, text=True)
    if proc.returncode:
        raise SystemExit(output.read_text())

def symbols(nm, path, *flags):
    result = {}
    for line in capture(nm, *flags, "--format=posix", path).splitlines():
        fields = line.split()
        if len(fields) >= 2 and len(fields[1]) == 1:
            result[fields[0]] = fields[1]
    return result

def unversion(name):
    return name.split("@", 1)[0]

def driver_text():
    text = "int main(void) { return 0; }\n"
    decls = [f"extern __typeof__(retro_{name}) {PREFIX}{name};" for name in ABI]
    fields = [f"    __typeof__(&retro_{name}) {name};" for name in ABI]
    values = [f"    .{name} = &{PREFIX}{name}," for name in ABI]
    return "\n".join([
        '#include "libretro.h"', *decls, 'const struct {', *fields,
        '} nightshade_vita_link_functions = {', *values, '};', text,
    ])

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--core", type=Path, required=True, help="symbol-isolated Vita3K ELF relocatable")
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--gl", type=Path, required=True)
    parser.add_argument("--pie", type=Path, required=True)
    parser.add_argument("--unwind", type=Path, required=True)
    parser.add_argument("--libretro-header", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--clang", default="clang-18")
    parser.add_argument("--lld", default="ld.lld-18")
    parser.add_argument("--nm", default="llvm-nm-18")
    parser.add_argument("--readelf", default="llvm-readelf-18")
    args = parser.parse_args()
    inp = args.core.resolve(strict=True)
    sdk = args.sdk.resolve(strict=True)
    graphics = args.gl.resolve(strict=True) / "lib"
    sdk_lib = sdk / "target/lib"
    pie = args.pie.resolve(strict=True)
    unwind = args.unwind.resolve(strict=True)
    graphics_script = graphics / "libPS5OpenGL.a"
    gl_archive = graphics / "libps5_opengl_core33.a"
    libs = [sdk_lib / name for name in CXX_ARCHIVES]
    providers = [sdk_lib / name for name in RUNTIMES] + [graphics / name for name in GRAPHICS_DSOS]
    for p in [graphics_script, gl_archive, *libs, *providers]:
        if not p.is_file():
            raise SystemExit(f"Required official SDK link input is missing: {p}")
    if digest(gl_archive) != SDK_GL_SHA256:
        raise SystemExit("Unexpected frozen PS5 OpenGL 1.0.2 archive digest")
    expected = {PREFIX + name for name in ABI}
    actual = symbols(args.nm, inp, "--defined-only", "--extern-only")
    if set(actual) != expected or any(typ != "T" for typ in actual.values()):
        raise SystemExit("Unexpected isolated API exports. Missing " + repr(sorted(expected - actual.keys()))
                         + ". Extra " + repr(sorted(actual.keys() - expected)))
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    lines = sorted([(digest(item), str(item)) for item in [inp, pie, unwind, gl_archive, graphics_script, *libs, *providers]])
    (out / "inputs.sha256").write_text("".join(d + "  " + n + "\n" for d, n in lines))
    (out / "input.imports").write_text(capture(args.nm, "--undefined-only", "--demangle", inp))
    (out / "toolchain.txt").write_text(capture(args.clang, "--version") + capture(args.lld, "--version"))
    (out / "expected-api.txt").write_text("\n".join(sorted(expected)) + "\n")
    transcript = out / "commands.txt"
    driver = out / "probe.c"
    driver.write_text(driver_text())
    header = args.libretro_header.resolve(strict=True)
    (out / "libretro.h").write_bytes(header.read_bytes())
    driver_obj = out / "probe.o"
    record(out / "compile.log", transcript, args.clang, "--target=x86_64-sie-ps5",
           "--sysroot=" + str(sdk), "-isystem", sdk / "target/include",
           "-std=c11", "-Wall", "-Wextra", "-Werror", "-fPIC", "-fno-stack-protector",
           "-femulated-tls", "-ffunction-sections", "-fdata-sections",
           "-c", driver, "-o", driver_obj)
    anchor = "nightshade_vita_link_functions"
    elf = out / "vita-link-probe.elf"
    record(out / "link.log", transcript, args.lld, "-pie", "-e", "main", "--no-dynamic-linker",
           "-z", "defs", "-z", "noexecstack", "--eh-frame-hdr", "--build-id=sha1",
           "--gc-sections", "--undefined=" + anchor, "--error-limit=0",
           "--as-needed", "-L" + str(sdk_lib), "-L" + str(graphics),
           "-T", pie, "-T", unwind, "-Map=" + str(out / "link.map"), "-o", elf,
           driver_obj, inp, "--start-group", graphics_script, *libs, *providers, "--end-group")
    header = capture(args.readelf, "--file-header", "--program-headers", "--dynamic", "--wide", elf)
    (out / "elf.txt").write_text(header)
    if not all(term in header for term in ("ELF64", "Advanced Micro Devices X86-64", "(FLAGS_1)")) \
            or not re.search(r"Type:\s+DYN\b", header) or not re.search(r"\(FLAGS_1\)\s+PIE\b", header):
        raise SystemExit("The link output is not the expected 64-bit x86 PIE")
    program_headers = [line.split() for line in header.splitlines() if line.split()]
    load_flags = ["".join(row[6:-1]) for row in program_headers if row[0] == "LOAD"]
    # The pinned script emits explicit PHDRS rather than the generic ELF stack header.
    if load_flags != ["RE", "R", "RW", "RW"]:
        raise SystemExit("Unexpected PS5 load segment permissions: " + repr(load_flags))
    if any(row[0] == "INTERP" or (row[0] == "GNU_STACK" and "E" in "".join(row[6:-1]))
           for row in program_headers):
        raise SystemExit("Unexpected ELF interpreter or executable stack request")
    dynamic_needed = set(re.findall(r"\(NEEDED\).*\[([^\]]+)\]", header))
    (out / "needed.txt").write_text("\n".join(sorted(dynamic_needed)) + "\n")
    available = {}
    for library in providers:
        dynamic = capture(args.readelf, "--dynamic", "--wide", library)
        names = set(re.findall(r"\(SONAME\).*\[([^\]]+)\]", dynamic)) or {library.name}
        public = {unversion(name) for name in symbols(args.nm, library, "--dynamic", "--defined-only")}
        for library_name in names:
            available[library_name] = public
    if dynamic_needed - available.keys():
        raise SystemExit("Unexpected dynamic SDK providers: " + repr(sorted(dynamic_needed - available.keys())))
    imports = symbols(args.nm, elf, "--dynamic", "--undefined-only")
    (out / "dynamic.imports").write_text("".join(kind + " " + name + "\n" for name, kind in sorted(imports.items())))
    providers_by_symbol = {name: sorted(library for library in dynamic_needed if unversion(name) in available[library])
                           for name in imports}
    (out / "import-providers.txt").write_text("".join(f"{name} {' '.join(libs) or '-'}\n"
        for name, libs in sorted(providers_by_symbol.items())))
    unresolved = {name for name, libs in providers_by_symbol.items() if not libs and imports[name] == "U"}
    optional = {name for name, libs in providers_by_symbol.items() if not libs and imports[name] != "U"}
    (out / "optional-unresolved.txt").write_text("".join(name + "\n" for name in sorted(optional)))
    if unresolved:
        raise SystemExit("Imports without a linked SDK provider: " + repr(sorted(unresolved)))
    linked = symbols(args.nm, elf, "--defined-only")
    if not expected <= linked.keys():
        raise SystemExit("The link discarded required APIs: " + repr(sorted(expected - linked.keys())))
    print("PASS: SDK PIE retains all 25 typed Vita3K libretro entry points")
    print("NEEDED", ", ".join(sorted(dynamic_needed)))
    print(len(imports), "dynamic imports", len(unresolved), "unresolved strong,", len(optional), "unresolved weak")
    print(digest(elf), elf)

if __name__ == "__main__":
    main()
