#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check mGBA's PS5 configuration-folder and memory code on the host, before and after the pinned patches.

Compiles mGBA's own config.c, directories.c and configuration sources with -D__PROSPERO__
and getcwd/getenv replaced by functions that abort, then runs the configuration entry
points the libretro core reaches (headless/systems/retro_mgba_config_check.c). The
unpatched pinned source must abort in getcwd; the patched source must pass. The same is
done for posix/memory.c with mmap aborting (headless/systems/retro_mgba_memory_check.c).
Object-level checks compile config.c, gb/core.c and gba/core.c with -D__PROSPERO__ -c: the
patched config.c must not reference getcwd, __getcwd_chk, getenv, secure_getenv or realpath,
and the patched GB/GBA cores must neither reference mCoreConfigDirectory nor contain a
"/<model>_bios.bin" path; the unpatched objects must show them.
This is host evidence for the PS5 code paths, not console execution.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tarfile
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--deps-dir", type=Path, default=root / ".deps",
                    help="Dependency checkout storage used by build-retro-core.py")
args = parser.parse_args()
pin = json.loads((root / "tools/retro-cores.json").read_text())["cores"]["mgba"]
checkout = args.deps_dir.resolve() / "mgba-libretro"
if not checkout.is_dir():
    parser.error("Fetch the pinned core first: python3 tools/build-retro-core.py mgba --platform host")
revision = subprocess.check_output(["git", "-C", str(checkout), "rev-parse", "HEAD"], text=True).strip()
if revision != pin["revision"]:
    raise SystemExit("The mGBA checkout differs from its pin; it was left unchanged: " + str(checkout))
patches = pin.get("patches", [])
names = {Path(patch["path"]).name for patch in patches}
if not {"mgba-ps5-config.patch", "mgba-ps5-memory.patch"} <= names:
    raise SystemExit("tools/retro-cores.json no longer pins the mGBA PS5 configuration and memory patches")

config_sources = ["src/core/config.c", "src/core/directories.c", "src/util/configuration.c", "src/util/table.c",
                  "src/util/hash.c", "src/util/string.c", "src/util/gbk-table.c", "src/util/formatting.c",
                  "src/third-party/inih/ini.c"]
# The libretro target's definitions with the PS5 build's function set (mGBA's CMakeLists.txt
# uses that fixed set for static cross builds); the host C library only adds what it needs.
defines = ["-D__PROSPERO__", "-D__LIBRETRO__", "-D_GNU_SOURCE", "-DENABLE_VFS", "-DENABLE_DIRECTORIES",
           "-DMINIMAL_CORE=2", "-DMGBA_STANDALONE", "-DDISABLE_THREADING", "-DHAVE_STRDUP", "-DHAVE_STRNDUP",
           "-DHAVE_LOCALE", "-DHAVE_STRTOF_L", "-DHAVE_LOCALTIME_R"]
compiler = os.environ.get("CC", "cc")
sanitize = os.environ.get("SYSTEMS_SANITIZE") == "1"
if sys.platform == "darwin":
    defines += ["-D_DARWIN_C_SOURCE", "-DHAVE_XLOCALE", "-DHAVE_STRLCPY"]
else:
    with tempfile.TemporaryDirectory(prefix="nightshade-strlcpy-") as probe:
        test = Path(probe) / "probe.c"
        test.write_text("#include <string.h>\nint main(void) { char b[2]; return (int) strlcpy(b, \"a\", 2); }\n")
        if subprocess.run([compiler, "-D_GNU_SOURCE", str(test), "-o", str(Path(probe) / "probe")],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
            defines.append("-DHAVE_STRLCPY")


def build(source, harness, sources, binary, sanitized, extra=()):
    # -fwrapv as mGBA's own build sets it.
    command = [compiler, "-std=gnu11", "-g", "-O1", "-w", "-fwrapv", *defines, *extra,
               "-I" + str(source / "include"), "-I" + str(source / "src"), str(root / "headless/systems" / harness),
               *[str(source / path) for path in sources], "-o", str(binary)]
    if sanitized:
        # Upstream MurmurHash3 (src/util/hash.c) indexes blocks backwards with a negative
        # left shift; that is outside this check, so only that UBSan category is excluded.
        command += ["-fsanitize=address,undefined", "-fno-sanitize=shift-base", "-fno-omit-frame-pointer",
                    "-fno-sanitize-recover=undefined"]
    if sys.platform == "darwin":
        # The unpatched config.c falls through to its macOS bundle lookup after getcwd.
        command += ["-framework", "CoreFoundation"]
    else:
        command += ["-lm"]
    subprocess.run(command, check=True)


# The libretro target's core definitions, for compiling gb/core.c and gba/core.c alone.
core_defines = ["-DM_CORE_GB", "-DM_CORE_GBA", "-DCOLOR_16_BIT", "-DCOLOR_5_6_5"]
nm_tool = os.environ.get("NM", "nm")
forbidden_imports = {"getcwd", "__getcwd_chk", "getenv", "secure_getenv", "realpath", "__realpath_chk"}
bios_paths = {"src/gb/core.c": [b"/gb_bios.bin", b"/sgb_bios.bin", b"/gbc_bios.bin"],
              "src/gba/core.c": [b"/gba_bios.bin"]}
all_bios_paths = [path for paths in bios_paths.values() for path in paths]


def compile_object(source, path, output):
    subprocess.run([compiler, "-std=gnu11", "-O1", "-w", "-fwrapv", *defines, *core_defines,
                    "-I" + str(source / "include"), "-I" + str(source / "src"), "-c", str(source / path),
                    "-o", str(output)], check=True)
    data = output.read_bytes()
    undefined = set()
    for line in subprocess.check_output([nm_tool, "-u", str(output)], text=True).splitlines():
        if line.split():
            name = line.split()[-1]
            # Compare C names: macOS adds a leading underscore and may add a variant suffix
            # (_realpath$DARWIN_EXTSN); ELF may add a version (name@VERSION).
            if sys.platform == "darwin" and name.startswith("_"):
                name = name[1:]
            undefined.add(name.split("$", 1)[0].split("@", 1)[0])
    return undefined, {path for path in all_bios_paths if path + b"\0" in data}


def check_objects(trees, folder):
    """Fail unless the patched objects drop what the unpatched ones reference."""
    problems = []

    def report(ok, text):
        print(("PASS: " if ok else "FAIL: ") + text)
        if not ok:
            problems.append(text)

    for label, tree in trees.items():
        undefined, _ = compile_object(tree, "src/core/config.c", folder / (label + "-config.o"))
        reached = sorted(undefined & forbidden_imports)
        listed = ", ".join(reached) if reached else "none of " + ", ".join(sorted(forbidden_imports))
        if label == "unpatched":
            # The unpatched source is the before-evidence: it must still show both calls.
            report(bool({"getcwd", "__getcwd_chk"} & undefined) and "getenv" in undefined,
                   "unpatched PS5 config.c object references " + listed)
        else:
            report(not reached, "patched PS5 config.c object references " + listed)
        for path, expected in bios_paths.items():
            undefined, strings = compile_object(tree, path, folder / (label + "-" + Path(path).parent.name + ".o"))
            directory = "mCoreConfigDirectory" in undefined
            shown = ", ".join((["mCoreConfigDirectory"] if directory else []) +
                              sorted(s.decode() for s in strings)) or "no mCoreConfigDirectory reference and no BIOS path"
            if label == "unpatched":
                report(directory and strings == set(expected), "unpatched PS5 " + path + " object: " + shown)
            else:
                report(not (directory or strings), "patched PS5 " + path + " object: " + shown)
    if problems:
        raise SystemExit("FAIL: " + "; ".join(problems))


def run(binary):
    result = subprocess.run([str(binary)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
    return result.returncode, result.stdout


with tempfile.TemporaryDirectory(prefix="nightshade-mgba-config-") as temporary:
    folder = Path(temporary)
    archive = folder / "source.tar"
    subprocess.run(["git", "-C", str(checkout), "archive", "--format=tar", "-o", str(archive), pin["revision"]],
                   check=True)
    environment = dict(os.environ, GIT_CEILING_DIRECTORIES=str(folder))
    trees = {}
    for label in ("unpatched", "patched"):
        tree = folder / label
        tree.mkdir()
        with tarfile.open(archive) as package:
            for entry in package.getmembers():
                path = Path(entry.name)
                if path.is_absolute() or ".." in path.parts or entry.issym() or entry.islnk():
                    raise SystemExit("Unsupported path/link in core archive: " + entry.name)
            package.extractall(tree)
        trees[label] = tree
    for patch in patches:
        path = root / patch["path"]
        if hashlib.sha256(path.read_bytes()).hexdigest() != patch["sha256"]:
            raise SystemExit("Core patch differs from its pinned identity: " + str(path))
        subprocess.run(["git", "apply", "--whitespace=error-all", str(path)], cwd=trees["patched"],
                       env=environment, check=True)

    check_objects(trees, folder)

    # Each unpatched variant must abort with its message; the patched source must pass.
    checks = (("configuration", "retro_mgba_config_check.c", config_sources, sanitize,
               (((), "FAIL: mGBA called getcwd"),
                (("-DNIGHTSHADE_ALLOW_GETCWD",), 'FAIL: mGBA called getenv("XDG_CONFIG_HOME")'))),
              ("memory", "retro_mgba_memory_check.c", ["src/platform/posix/memory.c"], False,
               (((), "FAIL: mGBA mapped 33554432 bytes of anonymous memory"),)))
    for name, harness, sources, sanitized, failures in checks:
        for index, (extra, expected_failure) in enumerate(failures):
            binary = folder / ("unpatched-" + name + "-" + str(index))
            build(trees["unpatched"], harness, sources, binary, sanitized, extra)
            code, output = run(binary)
            if code != -signal.SIGABRT or expected_failure not in output:
                sys.stdout.write(output)
                raise SystemExit("The unpatched " + name + " check did not abort as expected (exit " + str(code) + ")")
            print("PASS: unpatched pinned mGBA aborts in the PS5 " + name + " check" +
                  (" (" + " ".join(extra) + ")" if extra else "") + ": " + expected_failure.split(": ", 1)[1])
        binary = folder / ("patched-" + name)
        build(trees["patched"], harness, sources, binary, sanitized)
        code, output = run(binary)
        sys.stdout.write(output)
        if code != 0:
            raise SystemExit("The patched " + name + " check failed (exit " + str(code) + ")")
print("PASS: patched mGBA " + pin["revision"][:12] + " runs its PS5 configuration and memory paths without "
      "getcwd, getenv or mmap" + (" under ASan/UBSan" if sanitize else ""))
