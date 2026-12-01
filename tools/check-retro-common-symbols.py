#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check that native core builds refuse common symbols, using the steps build-retro-core.py runs.

build-retro-core.py combines and isolates a PS5 core with retro_common_symbols.isolate_static_core;
this check calls that same function on a two-object ELF fixture. With a tentative definition
compiled -fcommon the build must stop at its static inputs; with the refusals switched off, the
same steps show the common surviving `ld.lld -r` and becoming a storage-less local that the
global-symbol check accepts, and each artefact is refused. Compiled -fno-common, all three
refusals run, in order, and pass with the variable allocated and local. A common whose name contains a space is
also detected. The builder's calls are verified with Python's ast. Optional `--scan` paths
(e.g. a built `<core>-native.o`) must contain no common symbol.

Needs clang, ld.lld, llvm-ar, llvm-nm and llvm-objcopy; versioned -18 names are preferred, as
the native build uses. A missing tool fails the check; it is never skipped.
"""
import argparse
import ast
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools"))
import retro_common_symbols  # noqa: E402
from retro_common_symbols import common_symbols, isolate_static_core, require_no_common_symbols  # noqa: E402

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--scan", type=Path, nargs="*", default=[],
                    help="Built objects or archives that must contain no common symbol")
args = parser.parse_args()

searched = ["/usr/lib/llvm-18/bin", "/opt/homebrew/opt/llvm/bin", "/usr/local/opt/llvm/bin"]


def tool(*names):
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    for prefix in searched:
        for name in names:
            if Path(prefix, name).is_file():
                return str(Path(prefix, name))
    print("FAIL: required LLVM tool not found: " + " or ".join(names) + " (searched PATH and " +
          ", ".join(searched) + "). Install LLVM 18, e.g. the clang-18, lld-18 and llvm-18 packages.")
    raise SystemExit(1)


clang = tool("clang-18", "clang")
lld = tool("ld.lld-18", "ld.lld")
ar = tool("llvm-ar-18", "llvm-ar")
nm = tool("llvm-nm-18", "llvm-nm")
objcopy = tool("llvm-objcopy-18", "llvm-objcopy")
tools = {"lld": lld, "nm": nm, "objcopy": objcopy}
print("Tools: " + ", ".join((clang, lld, ar, nm, objcopy)))


def calls(tree, name):
    return [node for node in ast.walk(tree) if isinstance(node, ast.Call)
            and isinstance(node.func, ast.Name) and node.func.id == name]


# The builder must run the shared steps once, in its PS5 branch, with only core, inputs and
# output folder: the default LLVM 18 tools, nothing else that could change the steps.
builder = ast.parse((root / "tools/build-retro-core.py").read_text())
imported = any(isinstance(node, ast.ImportFrom) and node.module == "retro_common_symbols" and
               any(alias.name == "isolate_static_core" for alias in node.names) for node in ast.walk(builder))
ps5_branches = [node for node in ast.walk(builder) if isinstance(node, ast.If) and isinstance(node.test, ast.Compare)
                and isinstance(node.test.comparators[0], ast.Constant) and node.test.comparators[0].value == "ps5"
                and ast.unparse(node.test.left) == "args.platform"]
in_ps5 = [call for branch in ps5_branches for call in calls(branch, "isolate_static_core")]
if not imported or len(calls(builder, "isolate_static_core")) != 1 or len(in_ps5) != 1 or \
        [ast.unparse(a) for a in in_ps5[0].args] != ["args.core", "static_inputs", "out"] or in_ps5[0].keywords:
    raise SystemExit("FAIL: build-retro-core.py must call isolate_static_core(args.core, static_inputs, out) "
                     "once, in its PS5 branch")

# The shared steps must refuse commons before ld -r, after it, and after objcopy, as plain
# statements of the function itself (not conditional), and take no option that could skip them.
module = ast.parse((root / "tools/retro_common_symbols.py").read_text())
function = next(node for node in module.body if isinstance(node, ast.FunctionDef) and node.name == "isolate_static_core")
parameters = [a.arg for a in function.args.posonlyargs + function.args.args + function.args.kwonlyargs]
if parameters != ["core", "static_inputs", "out", "lld", "nm", "objcopy"] or function.args.vararg or \
        function.args.kwarg:
    raise SystemExit("FAIL: isolate_static_core has parameters " + str(parameters) + "; nothing may skip its refusals")
steps = []
for statement in function.body:
    call = statement.value if isinstance(statement, ast.Expr) and isinstance(statement.value, ast.Call) else None
    if call and isinstance(call.func, ast.Name) and call.func.id == "require_no_common_symbols":
        steps.append((call.lineno, "require " + ast.unparse(call.args[0])))
for call in ast.walk(function):
    if isinstance(call, ast.Call) and ast.unparse(call.func) == "subprocess.run" and \
            isinstance(call.args[0], ast.List) and isinstance(call.args[0].elts[0], ast.Name):
        steps.append((call.lineno, "run " + call.args[0].elts[0].id))
order = [step for _, step in sorted(steps)]
expected = ["require static_inputs", "run lld", "require [linked]", "run objcopy", "require [isolated]"]
if order != expected:
    raise SystemExit("FAIL: isolate_static_core steps are " + str(order) + ", expected " + str(expected))
print("PASS: build-retro-core.py runs the shared steps, which refuse commons before ld -r, after it and after "
      "isolation")

core = "fixture"
sources = {
    # A tentative definition (no initializer, no extern) and an interface function using it.
    "state.c": "int shared_state;\nint retro_run(void) { return ++shared_state; }\n"
               "int retro_load_game(void) { return shared_state = 0; }\n",
    "helper.c": "extern int shared_state;\nint helper_value(void) { return shared_state; }\n",
}


def compile_fixture(folder, flag, files=sources):
    folder.mkdir()
    objects = []
    for name, text in files.items():
        source = folder / name
        source.write_text(text)
        objects.append(folder / (source.stem + ".o"))
        subprocess.run([clang, "--target=x86_64-unknown-freebsd", "-O2", flag, "-c", str(source),
                        "-o", str(objects[-1])], check=True)
    library = folder / (core + "_libretro.a")
    subprocess.run([ar, "rcs", str(library), *map(str, objects)], check=True)
    return library


def refused(paths, stage):
    try:
        require_no_common_symbols(paths, nm, stage)
    except SystemExit as error:
        return str(error)
    return None


with tempfile.TemporaryDirectory(prefix="nightshade-common-") as temporary:
    folder = Path(temporary)

    library = compile_fixture(folder / "common", "-fcommon")
    found = common_symbols([library], nm)
    assert found == [(str(library) + "(state.o)", "shared_state")], found
    try:
        isolate_static_core(core, [library], folder / "common", **tools)
        raise AssertionError("the build accepted -fcommon inputs")
    except SystemExit as error:
        message = str(error)
    assert message.startswith("Static core inputs: 1 common symbol(s)") and "shared_state" in message, message
    assert not (folder / "common" / (core + "-linked.o")).exists(), "ld -r ran after refusing the inputs"
    print("PASS: the build's steps refuse the -fcommon fixture at its static inputs: state.o: shared_state")

    # The same steps with the refusals replaced by a no-op, inside this check only: what the
    # build produced before they existed.
    (folder / "unchecked").mkdir()
    retro_common_symbols.require_no_common_symbols = lambda paths, nm, stage: None
    try:
        isolated = isolate_static_core(core, [library], folder / "unchecked", **tools)
    finally:
        retro_common_symbols.require_no_common_symbols = require_no_common_symbols
    linked = folder / "unchecked" / (core + "-linked.o")
    assert refused([linked], "The combined core object"), "ld -r output kept no common symbol"
    message = refused([isolated], "The isolated core object")
    assert message and "shared_state" in message, message
    print("PASS: without the refusals the common survives ld.lld -r and isolation makes it a storage-less "
          "local that the global-symbol check accepts; both objects are refused")

    library = compile_fixture(folder / "clean", "-fno-common")
    stages = []

    def recording(paths, nm, stage):
        stages.append(stage)
        return require_no_common_symbols(paths, nm, stage)

    retro_common_symbols.require_no_common_symbols = recording
    try:
        isolated = isolate_static_core(core, [library], folder / "clean", **tools)
    finally:
        retro_common_symbols.require_no_common_symbols = require_no_common_symbols
    assert stages == ["Static core inputs", "The combined core object", "The isolated core object"], stages
    assert not common_symbols([library, folder / "clean" / (core + "-linked.o"), isolated], nm)
    listing = subprocess.check_output([nm, str(isolated)], text=True).split()
    assert listing[listing.index("shared_state") - 1] == "b", "the variable must be allocated in .bss and local"
    exported = subprocess.check_output([nm, "--defined-only", "--extern-only", str(isolated)], text=True).split()
    assert exported[2::3] == [core + "_retro_load_game", core + "_retro_run"], exported
    print("PASS: the -fno-common fixture passes all three refusals, run in order (" + "; ".join(stages) +
          "); shared_state is allocated, local and hidden")

    spaced = {"spaced.c": 'int spaced __asm__("spaced name");\nint spaced_value(void) { return spaced; }\n'}
    library = compile_fixture(folder / "spaced", "-fcommon", spaced)
    found = common_symbols([library], nm)
    assert found == [(str(library) + "(spaced.o)", "spaced name")], found
    assert refused([library], "Static core inputs")
    library = compile_fixture(folder / "spaced-clean", "-fno-common", spaced)
    assert not common_symbols([library], nm)
    print('PASS: a common symbol named "spaced name" is detected, and its -fno-common build is not')

failed = False
for path in args.scan:
    message = refused([path], str(path))
    if message:
        failed = True
        print("FAIL: " + message.splitlines()[0])
    else:
        print("PASS: no common symbols in " + str(path))
if failed:
    raise SystemExit(1)
print("PASS: native core builds refuse common symbols before and after ld -r and isolation")
