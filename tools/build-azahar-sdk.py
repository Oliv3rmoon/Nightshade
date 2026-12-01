#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build or verify Nightshade's optional software-only 3DSX core for the ordinary SDK."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile

from retro_azahar_source import source_tree_digest
from retro_common_symbols import isolate_static_core
from retro_source import digest


ROOT = Path(__file__).resolve().parents[1]
LOCK = ROOT / "tools/retro-azahar-dev.json"
EXPORT_LIST = "source/src/citra_libretro/libretro.osx.def"
OPTIONS = {
    "CMAKE_BUILD_TYPE": "Release",
    "CMAKE_POLICY_VERSION_MINIMUM": "3.5",
    "CMAKE_C_FLAGS_RELEASE": "-O1 -DNDEBUG -ffunction-sections -fdata-sections",
    "CMAKE_CXX_FLAGS_RELEASE": "-O1 -DNDEBUG -frtti -ffunction-sections -fdata-sections",
    "NIGHTSHADE_AZAHAR_HOMEBREW": "ON",
    "NIGHTSHADE_AZAHAR_STATIC": "ON",
    "ENABLE_LIBRETRO": "ON",
    "ENABLE_SOFTWARE_RENDERER": "ON",
    "ENABLE_OPENGL": "OFF",
    "ENABLE_VULKAN": "OFF",
    "ENABLE_BUILTIN_KEYBLOB": "OFF",
    "ENABLE_TESTS": "OFF",
    "ENABLE_LTO": "OFF",
    "CITRA_USE_PRECOMPILED_HEADERS": "OFF",
    "CITRA_WARNINGS_AS_ERRORS": "OFF",
    "USE_SYSTEM_BOOST": "OFF",
    "ENABLE_ASM": "OFF",
    "HAVE_SYSLOG_R": "OFF",
    "HAVE_EXPLICIT_BZERO": "OFF",
    "HAVE_TIMINGSAFE_MEMCMP": "OFF",
}
FORBIDDEN = re.compile(
    r"(?:socket(?:pair)?|connect|bind|listen|accept4?|"
    r"send(?:to|msg)?|recv(?:from|msg)?|shutdown|"
    r"getaddrinfo|gethostbyname|getifaddrs|getsockname|getpeername|[gs]etsockopt|"
    r"dlopen|dlclose|dlsym|mprotect|syscall|sceNet\w*)"
)
ARTIFACTS = {
    "source_archive_sha256": "source.tar",
    "native_object_sha256": "azahar-native.o",
    "link_probe_sha256": "azahar-sdk-link.elf",
}


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def read_lock():
    lock = json.loads(LOCK.read_text())
    patch = lock["patch"]
    require(digest(ROOT / patch["path"]) == patch["sha256"], "Azahar patch differs from its lock.")
    for path, expected in lock["headers"].items():
        require(digest(ROOT / path) == expected, "Azahar header differs from its lock: " + path)
    return lock


def exports_from_archive(archive):
    with tarfile.open(archive, "r:") as source:
        with source.extractfile(EXPORT_LIST) as contents:
            exports = re.findall(r"^_(retro_[a-z0-9_]+)$", contents.read().decode(), re.M)
    require(len(set(exports)) == len(exports) == 25, "Unexpected Azahar libretro export list.")
    return sorted(exports)


def symbols(path, *options):
    output = subprocess.check_output(["llvm-nm-18", *options, str(path)], text=True)
    return {line.split()[-1] for line in output.splitlines() if line.split() and not line.endswith(":")}


def audit(object_file, probe, exports):
    actual = symbols(object_file, "--defined-only", "--extern-only")
    require(actual == {"azahar_" + name for name in exports}, "Unexpected isolated Azahar interface.")
    for path in [object_file, probe]:
        blocked = sorted(name for name in symbols(path, "--undefined-only") if FORBIDDEN.fullmatch(name))
        require(not blocked, "Azahar imports unsupported APIs: " + ", ".join(blocked))
    header = subprocess.check_output(["llvm-readelf-18", "-h", str(probe)], text=True)
    require(re.search(r"Type:\s+DYN", header) and re.search(r"Machine:\s+Advanced Micro Devices X86-64", header),
            "The Azahar SDK probe must be an x86-64 PIE.")
    dynamic = subprocess.check_output(["llvm-readelf-18", "-d", str(probe)], text=True)
    needed = set(re.findall(r"\(NEEDED\).*?\[(.*?)\]", dynamic))
    require(needed == {"libSceLibcInternal.sprx", "libkernel.sprx"},
            "Azahar SDK probe requires unexpected runtime libraries: " + ", ".join(sorted(needed)))


def expected_receipt(lock):
    revision = lock["source"]["revision"]
    lock_sha = digest(LOCK)
    return {"schema": 1, "core": "azahar", "platform": "ps5", "revision": revision,
            "build_identity": revision + "+" + lock_sha[:16], "source_lock_sha256": lock_sha,
            "source_archive_sha256": lock["source_archive_sha256"], "configure": OPTIONS,
            "scope": "experimental 3DSX homebrew", "runtime_verified": False}


def verify(bundle, lock):
    receipt = json.loads((bundle / "build-receipt.json").read_text())
    require(all(receipt.get(k) == v for k, v in expected_receipt(lock).items()),
            "Azahar SDK receipt does not match the locked software-only build.")
    for field, filename in ARTIFACTS.items():
        require(digest(bundle / filename) == receipt.get(field), filename + " differs from the Azahar SDK receipt.")
    audit(bundle / "azahar-native.o", bundle / "azahar-sdk-link.elf", exports_from_archive(bundle / "source.tar"))
    return receipt["build_identity"]


def link_probe(src, sdk, pie_script, work, object_file, exports):
    program = work / "link-probe.cpp"
    declarations = "\n".join(f'extern "C" decltype({name}) azahar_{name};' for name in exports)
    references = "\n".join(f"        reinterpret_cast<void (*)()>(azahar_{name})," for name in exports)
    program.write_text(f'''#include "libretro.h"
{declarations}
int main() {{
    void (*volatile proof[])() = {{
{references}
    }};
    return proof[0] && azahar_retro_api_version() == RETRO_API_VERSION ? 0 : 1;
}}
''')
    probe_object = work / "link-probe.o"
    probe = work / "azahar-sdk-link.elf"
    subprocess.run([
        "clang++-18", "--target=x86_64-sie-ps5", f"--sysroot={sdk}", "-isysroot", str(sdk),
        "-isystem", str(sdk / "target/include/c++/v1"), "-isystem", str(sdk / "target/include"),
        "-std=c++20", "-O1", "-fPIC", "-frtti", "-fexceptions", "-fcxx-exceptions", "-femulated-tls",
        "-fno-stack-protector", "-fvisibility-nodllstorageclass=default", "-ffunction-sections", "-fdata-sections",
        "-I" + str(src / "externals/libretro-common/libretro-common/include"),
        "-c", str(program), "-o", str(probe_object),
    ], check=True)
    subprocess.run([
        "ld.lld-18", "-pie", "-e", "main", "--no-dynamic-linker", "--gc-sections",
        "-L" + str(sdk / "target/lib"), "-T", str(pie_script), "-T", str(ROOT / "tools/unwind.ld"),
        str(probe_object), str(object_file), "--start-group",
        "-lSceLibcInternal", "-lkernel", "-lc", "-lc++", "-lc++abi", "-lunwind",
        "--end-group", "-o", str(probe),
    ], check=True)
    return probe


def build(args, lock):
    require(not args.output.exists() and not args.output.is_symlink(), "Choose a new Azahar SDK bundle directory.")
    closure, output, working = args.closure.resolve(), args.output.resolve(), args.build_dir.resolve()
    source, archive = closure / "source", closure / "source.tar"
    require(not working.is_relative_to(output) and not working.is_relative_to(source) and
            not output.is_relative_to(source), "Put build objects and bundle outside the source tree.")
    require(args.jobs > 0, "Choose at least one build job.")
    source_receipt = json.loads((closure / "source-receipt.json").read_text())
    receipt = expected_receipt(lock)
    require(source_receipt.get("source_lock_sha256") == receipt["source_lock_sha256"] and
            source_receipt.get("source_archive_sha256") == receipt["source_archive_sha256"] and
            digest(archive) == receipt["source_archive_sha256"] and
            source_tree_digest(source) == receipt["source_archive_sha256"],
            "Run tools/prepare-azahar-dev.py for the matching, unmodified Azahar source closure.")

    sdk = Path(os.environ["PS5_PAYLOAD_SDK"]).resolve()
    pie_script = args.pie_script.resolve()
    require((sdk / "target/lib").is_dir() and pie_script.is_file(), "Provide the ordinary SDK and application PIE script.")
    environment = dict(os.environ, PS5_PAYLOAD_SDK=str(sdk))
    subprocess.run([
        "cmake", "-S", str(source), "-B", str(working), "-G", "Ninja",
        "-DCMAKE_TOOLCHAIN_FILE=" + str(ROOT / "tools/retro-ps5.cmake"),
        "-DNIGHTSHADE_AZAHAR_HEADERS=" + str(source / ".nightshade-headers"),
        *[f"-D{name}={value}" for name, value in OPTIONS.items()],
    ], env=environment, check=True)
    subprocess.run(["cmake", "--build", str(working), "--target", "citra_libretro", "--parallel", str(args.jobs)],
                   env=environment, check=True)

    static_core = working / "src/citra_libretro/azahar_libretro.a"
    inputs = subprocess.check_output(["ninja", "-C", str(working), "-t", "inputs", "citra_libretro"], text=True)
    libraries = sorted({working / name for name in inputs.splitlines() if name.endswith(".a")} - {static_core})
    require(all(path.resolve().is_relative_to(working) for path in libraries),
            "The Azahar core must use only its pinned static dependency archives.")
    exports = exports_from_archive(archive)
    require({name for name in symbols(static_core, "--defined-only", "--extern-only") if name.startswith("retro_")}
            == set(exports), "Built Azahar static library differs from its libretro export list.")

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="azahar-sdk-", dir=output.parent) as temporary:
        work = Path(temporary)
        reachable = work / "azahar-reachable.o"
        subprocess.run([
            "ld.lld-18", "-r", "--gc-sections", *["--undefined=" + name for name in exports],
            "--whole-archive", str(static_core), "--no-whole-archive", "--start-group",
            *map(str, libraries), "--end-group", "-o", str(reachable),
        ], check=True)
        object_file = isolate_static_core("azahar", [reachable], work)
        probe = link_probe(source, sdk, pie_script, work, object_file, exports)
        audit(object_file, probe, exports)

        bundle = work / "bundle"
        bundle.mkdir()
        object_file.rename(bundle / object_file.name)
        probe.rename(bundle / probe.name)
        shutil.copyfile(archive, bundle / "source.tar")
        for field, filename in ARTIFACTS.items():
            receipt[field] = digest(bundle / filename)
        require(receipt["source_archive_sha256"] == lock["source_archive_sha256"],
                "The Azahar source archive changed during the build.")
        (bundle / "build-receipt.json").write_text(json.dumps(receipt, indent=2, sort_keys=True) + "\n")
        bundle.rename(output)
    print(output / "build-receipt.json")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    compiler = commands.add_parser("build")
    compiler.add_argument("--closure", type=Path, required=True)
    compiler.add_argument("--build-dir", type=Path, required=True, help="dedicated out-of-source CMake build")
    compiler.add_argument("--output", type=Path, required=True, help="fresh source and artifact bundle directory")
    compiler.add_argument("--pie-script", type=Path, required=True, help="ordinary application ps5-pie.ld")
    compiler.add_argument("--jobs", type=int, default=2)
    checker = commands.add_parser("verify")
    checker.add_argument("bundle", type=Path)
    args = parser.parse_args()
    try:
        lock = read_lock()
        if args.command == "build":
            build(args, lock)
        else:
            print(verify(args.bundle, lock))
    except (KeyError, OSError, ValueError, tarfile.TarError, subprocess.CalledProcessError) as failure:
        raise SystemExit("Azahar SDK: " + str(failure)) from None


if __name__ == "__main__":
    main()
