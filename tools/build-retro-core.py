#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a pinned libretro core without modifying the dependency's working tree.

Host builds produce a shared library for check-retro-session.py. PS5 builds require
an explicit native toolchain and produce a static library; integration/package checks
are separate. Both keep an exact source archive and build receipt beside the output.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile
import re
from retro_source import prepare as prepare_dependency, digest as file_digest
from retro_source import build_identity, mount_submodule, patched_snapshot, snapshot_contents
from retro_make_toolchain import export as export_make_toolchain
from retro_common_symbols import isolate_static_core, require_no_common_symbols

def link_static_exports(inputs, export_file, output):
    """Select the archive members needed by the pinned libretro ABI."""
    exports = [line.strip()[1:] for line in export_file.read_text().splitlines()
               if line.strip().startswith("_retro_")]
    if (len(exports) != len(set(exports)) or not {"retro_run", "retro_load_game"}.issubset(exports) or
            any(not re.fullmatch(r"retro_[a-z0-9_]+", name) for name in exports)):
        raise SystemExit("Invalid libretro static export list: " + str(export_file))
    require_no_common_symbols(inputs, "llvm-nm-18", "Static core inputs")
    subprocess.run(["ld.lld-18", "-r", *["--undefined=" + name for name in exports],
                    "--start-group", *map(str, inputs), "--end-group", "-o", str(output)], check=True)
    defined = subprocess.check_output(["llvm-nm-18", "--defined-only", "--extern-only", str(output)], text=True)
    retro_symbols = {line.split()[-1] for line in defined.splitlines()
                     if line.split() and line.split()[-1].startswith("retro_")}
    public = set(exports)
    if not public.issubset(retro_symbols):
        raise SystemExit("Static archive closure is missing declared libretro exports")
    # libretro-common also defines retro_* helpers used inside the core.
    internal = sorted(retro_symbols - public)
    if internal:
        subprocess.run(["llvm-objcopy-18", *["--localize-symbol=" + name for name in internal], str(output)], check=True)
    return output


root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
manifest = json.loads((root / "tools/retro-cores.json").read_text())
host_assessments = manifest.get("host_assessments", {})
pins = {**manifest["cores"], **host_assessments}
parser.add_argument("core", choices=sorted(pins))
parser.add_argument("--platform", choices=["host", "ps5"], default="host")
parser.add_argument("--toolchain", type=Path)
parser.add_argument("--deps-dir", type=Path, default=root / ".deps",
                    help="Dependency checkout storage (use a separate directory for isolated builds)")
parser.add_argument("--jobs", type=int, default=4)
parser.add_argument("--host-architecture", choices=["arm64", "x86_64"],
                    help="Build a separate macOS host core for this architecture")
args = parser.parse_args()
if args.host_architecture and (args.platform != "host" or sys.platform != "darwin"):
    parser.error("--host-architecture is only supported for macOS host builds")
if args.jobs < 1 or args.jobs > 64:
    parser.error("--jobs must be between 1 and 64")
if args.platform == "ps5" and args.core in host_assessments:
    parser.error(f"{args.core} is available as a host assessment while native verification is in progress")
if args.platform == "ps5" and (not args.toolchain or not args.toolchain.is_file()):
    parser.error("PS5 builds require --toolchain pointing to the native CMake toolchain")
core = pins[args.core]
if args.host_architecture and core.get("build_system", "cmake") != "cmake":
    parser.error("--host-architecture currently requires a CMake core")
patches = core.get("patches", [])
for patch in patches:
    path = root / patch["path"]
    if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != patch["sha256"]:
        raise SystemExit("Core patch differs from its pinned identity: " + str(path))
dependencies = core.get("dependencies", {})
for patch in patches:
    if patch.get("dependency") is not None and patch["dependency"] not in dependencies:
        raise SystemExit("Core patch names an unpinned dependency: " + str(patch["dependency"]))
identity = build_identity(core)
source = args.deps_dir.resolve() / (args.core + "-libretro")
out = root / "build/retro" / args.core / args.platform
if args.host_architecture:
    out = out.with_name("host-" + args.host_architecture)
if not source.exists():
    source.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["git", "init", str(source)], check=True)
    subprocess.run(["git", "-C", str(source), "remote", "add", "origin", core["repository"]], check=True)
    subprocess.run(["git", "-C", str(source), "fetch", "--depth=1", "origin", core["revision"]], check=True)
    subprocess.run(["git", "-C", str(source), "checkout", "--detach", "FETCH_HEAD"], check=True)
revision = subprocess.check_output(["git", "-C", str(source), "rev-parse", "HEAD"], text=True).strip()
if revision != core["revision"]:
    raise SystemExit("Core checkout differs from its pin; it was left unchanged: " + str(source))
out.mkdir(parents=True, exist_ok=True)
archive = out / "source.tar"
expected_archive = out / "source.expected.tar"
source_archive = ["git", "--literal-pathspecs", "-C", str(source), "archive", "--format=tar",
                  "-o", str(expected_archive), revision]
excluded_paths = set(core.get("excluded_source_paths", []))
if excluded_paths:
    tree = subprocess.check_output(["git", "-C", str(source), "ls-tree", "--name-only", "-z", revision])
    entries = [os.fsdecode(entry) for entry in tree.split(b"\0") if entry]
    included = [entry for entry in entries if entry not in excluded_paths]
    if not excluded_paths.issubset(entries) or not included:
        raise SystemExit("The core archive exclusion must select existing top-level paths and retain its build source")
    source_archive += ["--", *included]
subprocess.run(source_archive, check=True)
if archive.exists():
    if hashlib.sha256(archive.read_bytes()).digest() != hashlib.sha256(expected_archive.read_bytes()).digest():
        raise SystemExit("Existing source archive does not match the pinned revision; it was left unchanged")
    expected_archive.unlink()
else:
    expected_archive.rename(archive)
snapshot = out / "source"
marker = snapshot / ".nightshade-revision"
if snapshot.exists() and (not marker.exists() or marker.read_text().strip() != revision):
    raise SystemExit("Build snapshot differs from its pin; choose a fresh build directory: " + str(snapshot))
# Keep the complete Git archive and omit only explicitly pinned, unused symlinks
# from the extracted build tree. Never extract a link or special file.
with tarfile.open(archive) as package:
    ignored_links = set(core.get("ignored_source_symlinks", []))
    omitted_links = set()
    members = []
    for entry in package.getmembers():
        path = Path(entry.name)
        if path.is_absolute() or ".." in path.parts:
            raise SystemExit("Unsupported path in core archive: " + entry.name)
        if entry.issym() and entry.name in ignored_links:
            omitted_links.add(entry.name)
            continue
        if not (entry.isfile() or entry.isdir()):
            raise SystemExit("Unsupported link or file type in core archive: " + entry.name)
        members.append(entry)
    if omitted_links != ignored_links:
        raise SystemExit("Expected source archive symlink is missing: " + ", ".join(sorted(ignored_links - omitted_links)))
    if not snapshot.exists():
        snapshot.mkdir()
        package.extractall(snapshot, members=members)
        marker.write_text(revision + "\n")

    # Refuse locally edited build inputs even when the revision marker matches.
    expected_files = {".nightshade-revision"}
    for entry in members:
        if not entry.isfile():
            continue
        expected_files.add(entry.name)
        path = snapshot / entry.name
        archived = package.extractfile(entry)
        if path.is_symlink() or not path.is_file() or hashlib.sha256(path.read_bytes()).digest() != hashlib.sha256(archived.read()).digest():
            raise SystemExit("Build source was changed; it was left unchanged: " + str(path))
    actual_files = {str(p.relative_to(snapshot)) for p in snapshot.rglob("*") if p.is_file() or p.is_symlink()}
    if actual_files != expected_files:
        raise SystemExit("Build source contains unexpected files; it was left unchanged: " + str(snapshot))
build = out / "build"
# An archived dependency must never discover Nightshade's parent .git directory.
# This environment also applies to version scripts invoked during the build.
environment = dict(os.environ, GIT_CEILING_DIRECTORIES=str(out.resolve()))
dependency_receipts = {}
dependency_options = []
dependency_modules = []
dependency_sources = {}
for name, pin in sorted(dependencies.items()):
    if not re.fullmatch(r"[a-z][a-z0-9_-]*", name):
        raise SystemExit("Invalid pinned dependency name: " + name)
    archive_path, source_path = prepare_dependency(pin, args.deps_dir / (args.core + "-dependencies") / name,
                                                  out / "dependencies" / name)
    dependency_receipts[name] = {"repository": pin["repository"], "revision": pin["revision"],
                                  "source_archive_sha256": file_digest(archive_path)}
    source_path = patched_snapshot(source_path, [p for p in patches if p.get("dependency") == name],
                                   out / "dependencies" / name, root)
    dependency_sources[name] = source_path
    variable = name.upper().replace("-", "_")
    dependency_options += ["-DFETCHCONTENT_SOURCE_DIR_" + name.upper() + "=" + str(source_path),
                           "-DFETCHCONTENT_SOURCE_DIR_" + variable + "=" + str(source_path),
                           "-D" + variable + "_REPOSITORY_TAG=" + pin["revision"]]
    if (source_path / "cmake").is_dir():
        dependency_modules.append(str(source_path / "cmake"))
submodules = {name: pin for name, pin in dependencies.items() if "submodule" in pin}
if submodules and core.get("build_system", "cmake") != "cmake":
    raise SystemExit("Pinned Git submodules require a CMake core")
if core.get("build_system", "cmake") == "cmake":
    cmake_source = snapshot
    if patches or submodules:
        # Keep pristine inputs and a stable patched path for incremental CMake builds.
        cmake_source = out / ("patched-" + identity.split("+")[-1])
        # CMake caches its source path; a new patch identity gets a fresh build
        # directory, preserving earlier builds and their diagnostic evidence.
        build = out / ("build-" + identity.split("+")[-1])
        with tempfile.TemporaryDirectory(prefix="patch-", dir=out) as temporary:
            working = Path(temporary) / "source"
            shutil.copytree(snapshot, working)
            for patch in patches:
                if patch.get("dependency") is not None:
                    continue
                subprocess.run(["git", "apply", "--whitespace=error-all", str(root / patch["path"])],
                               cwd=working, check=True, env=environment)
            for name, pin in sorted(submodules.items()):
                mount_submodule(source, revision, pin, working, dependency_sources[name])
                dependency_receipts[name]["submodule"] = pin["submodule"]
            expected = snapshot_contents(working)
            if not cmake_source.exists():
                working.rename(cmake_source)
        if snapshot_contents(cmake_source) != expected:
            raise SystemExit("Patched build inputs changed; left unchanged: " + str(cmake_source))
    configure = ["cmake", "-S", str(cmake_source), "-B", str(build)]
    if args.host_architecture:
        configure += ["-DCMAKE_OSX_ARCHITECTURES=" + args.host_architecture]
    configure += ["-D" + key + "=" + value for key, value in core["configure"].items()]
    if args.platform == "ps5":
        configure += ["-D" + key + "=" + value for key, value in core.get("ps5_configure", {}).items()]
    configure += ["-DLIBRETRO_STATIC=" + ("ON" if args.platform == "ps5" else "OFF")]
    configure += dependency_options
    if dependencies:
        configure += ["-DFETCHCONTENT_FULLY_DISCONNECTED=ON", "-DCMAKE_MODULE_PATH=" + ";".join(dependency_modules)]
    configure += ["-DCMAKE_LIBRARY_OUTPUT_DIRECTORY=" + str(build.resolve()),
                  "-DCMAKE_ARCHIVE_OUTPUT_DIRECTORY=" + str(build.resolve())]
    if args.toolchain:
        configure += ["-DCMAKE_TOOLCHAIN_FILE=" + str(args.toolchain.resolve())]
    subprocess.run(configure, check=True, env=environment)
    subprocess.run(["cmake", "--build", str(build), "--target", core["target"], "-j" + str(args.jobs)], check=True, env=environment)
else:
    # Upstream Make builds write objects among their sources. Use a fresh disposable
    # copy, retaining the verified snapshot and previous successful output on failure.
    suffix = ".a" if args.platform == "ps5" else ".dylib" if sys.platform == "darwin" else ".so"
    target = core["target"] + suffix
    configure = ["make", "-f", core["makefile"], "-j" + str(args.jobs),
                 "platform=" + ("osx" if args.platform == "host" and sys.platform == "darwin" else "unix"),
                 "TARGET=" + target, "GIT_VERSION=" + revision[:12],
                 "STATIC_LINKING=" + ("1" if args.platform == "ps5" else "0")]
    configure += [key + "=" + value for key, value in core.get("make_options", {}).items()]
    configure += [key + "=" + value for key, value in core.get(args.platform + "_make_options", {}).items()]
    if args.platform == "ps5" and core.get("static_extra_sources"):
        # Some upstream static builds expect RetroArch to supply libretro-common.
        # Nightshade instead includes and isolates the core's exact bundled copy.
        objects = [str(Path(path).with_suffix(".o")) for path in core["static_extra_sources"]]
        configure.append("RETROARCH_OBJECTS=" + " ".join(objects))
    if args.toolchain:
        config = export_make_toolchain(args.toolchain, out, environment)
        for language, variable in (("C", "CC"), ("CXX", "CXX")):
            command = [config["CMAKE_" + language + "_COMPILER"]]
            target_triple = config["CMAKE_" + language + "_COMPILER_TARGET"]
            if target_triple:
                command.append("--target=" + target_triple)
            command += shlex.split(config["CMAKE_" + language + "_FLAGS"])
            if args.platform == "ps5":
                command += core.get("ps5_compile_options", {}).get(language, [])
            if config["CMAKE_SYSROOT"]:
                command.append("--sysroot=" + config["CMAKE_SYSROOT"])
            configure.append(variable + "=" + shlex.join(command))
        configure.append("AR=" + shlex.quote(config["CMAKE_AR"]))
    with tempfile.TemporaryDirectory(prefix="work-", dir=out) as temporary:
        working = Path(temporary) / "source"
        shutil.copytree(snapshot, working)
        # Make recipes can write objects beside sources, including those from
        # pinned dependencies. Stage copies alongside the disposable core tree.
        for name, source_path in dependency_sources.items():
            relative = Path(".nightshade-dependencies") / name
            shutil.copytree(source_path, working / relative)
            variable = "NIGHTSHADE_DEPENDENCY_" + name.upper().replace("-", "_")
            configure.append(variable + "=" + relative.as_posix())
        for patch in patches:
            if patch.get("dependency") is not None:
                continue
            command = ["git", "apply", "--whitespace=error-all", str(root / patch["path"])]
            subprocess.run(command, cwd=working, check=True, env=environment)
        subprocess.run(configure, cwd=working, check=True, env=environment)
        build.mkdir(exist_ok=True)
        os.replace(working / target, build / target)
libraries = [p for p in build.glob(core["target"] + ".*") if p.suffix in (".a", ".so", ".dylib")]
if len(libraries) != 1:
    raise SystemExit("Expected exactly one built core library: " + str(build))
library = libraries[0]
digest = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
native = {}
if args.platform == "ps5":
    # Keep a core's internal symbols out of Eden and future cores. Its only defined
    # global symbols are the explicitly prefixed libretro interface.
    static_inputs = [library]
    for name in core.get("static_link_libraries", []):
        if Path(name).name != name or not name.endswith(".a") or not (build / name).is_file():
            raise SystemExit("Missing or invalid static core dependency: " + name)
        static_inputs.append(build / name)
    archive_digests = {path.name: digest(path) for path in static_inputs}
    if export_path := core.get("static_link_exports"):
        static_inputs = [link_static_exports(static_inputs, cmake_source / export_path,
                                             out / (args.core + "-archive-closure.o"))]
    # ld -r leaves common symbols unallocated and isolation would make them local or
    # shared; the shared steps refuse them before and after combining and isolating.
    isolated = isolate_static_core(args.core, static_inputs, out)
    native = {"native_object": isolated.name, "native_object_sha256": digest(isolated),
              "static_inputs": archive_digests}
receipt = {"core": args.core, "platform": args.platform, "revision": revision,
           "build_identity": identity, "patches": patches,
           "dependencies": dependency_receipts,
           "source_archive_sha256": digest(archive), "library": str(library.relative_to(root)),
           "library_sha256": digest(library), "configure": configure,
           "toolchain_sha256": digest(args.toolchain) if args.toolchain else None,
           "license": core["license"], "runtime_verified": False, **native}
(out / "build-receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
print(library)
