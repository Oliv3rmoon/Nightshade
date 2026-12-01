# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Combine and isolate a static PS5 core, refusing common (tentative) symbols at every step.

`ld.lld -r` leaves a common symbol unallocated: the final link would size and place it.
Isolation then makes every non-interface symbol local, and a local common has no storage
at all (a later link resolves it to a small absolute address), or a global one can merge
with another core's or Eden's global of the same name. Neither produces a build error, so
the build checks for them itself. Used by build-retro-core.py and
tools/check-retro-common-symbols.py, which therefore exercise the same steps.
"""
import re
import subprocess

# One llvm-nm symbol line: value (hex, or blanks/dashes when there is none), type, name.
# The name is the rest of the line, so a name containing whitespace is kept whole.
_SYMBOL = re.compile(r"^([0-9a-fA-F]{16}|[0-9a-fA-F]{8}|-{16}|-{8}| {16}| {8}) (\S) (.+)$")


def common_symbols(paths, nm):
    """Return (location, symbol) for every common symbol, global or local, in these objects/archives."""
    found = []
    for path in paths:
        # All symbols, not --extern-only: isolation turns a common into a *local* common.
        output = subprocess.check_output([nm, "--no-sort", str(path)], text=True)
        member = None
        previous_blank = True
        for line in output.splitlines():
            match = _SYMBOL.match(line)
            if match:
                if match.group(2) in ("C", "c"):
                    found.append((str(path) + ("(" + member + ")" if member else ""), match.group(3)))
            elif previous_blank and line.endswith(":"):
                member = line[:-1]  # archive member header
            previous_blank = not line
    return found


def require_no_common_symbols(paths, nm, stage):
    """Stop the build when any common symbol is present; `stage` names the objects checked."""
    found = common_symbols(paths, nm)
    if found:
        listed = "\n".join("  " + location + ": " + symbol for location, symbol in found[:20])
        more = "\n  ... and " + str(len(found) - 20) + " more" if len(found) > 20 else ""
        raise SystemExit(stage + ": " + str(len(found)) + " common symbol(s) found. ld -r leaves them "
                         "unallocated and isolation would make them local or shared. Compile the core "
                         "with -fno-common.\n" + listed + more)


def isolate_static_core(core, static_inputs, out, lld="ld.lld-18", nm="llvm-nm-18", objcopy="llvm-objcopy-18"):
    """Combine static inputs into `<core>-native.o` whose only globals are `<core>_retro_*`.

    Keeps a core's internal symbols out of Eden and future cores. Writes `<core>-linked.o`,
    public-symbols.txt and renamed-symbols.txt beside it in `out` and returns the isolated
    object. Common symbols are refused before and after `ld -r` and after isolation; there
    is no way to skip that.
    """
    linked = out / (core + "-linked.o")
    isolated = out / (core + "-native.o")
    require_no_common_symbols(static_inputs, nm, "Static core inputs")
    subprocess.run([lld, "-r", "--whole-archive", *map(str, static_inputs), "--no-whole-archive", "-o", str(linked)], check=True)
    require_no_common_symbols([linked], nm, "The combined core object")
    symbols = subprocess.check_output([nm, "--defined-only", "--extern-only", str(linked)], text=True)
    exports = sorted({line.split()[-1] for line in symbols.splitlines() if line.split() and line.split()[-1].startswith("retro_")})
    if "retro_run" not in exports or "retro_load_game" not in exports:
        raise SystemExit("The core did not export its required libretro interface")
    keep = out / "public-symbols.txt"
    rename = out / "renamed-symbols.txt"
    keep.write_text("\n".join(exports) + "\n")
    rename.write_text("\n".join(name + " " + core + "_" + name for name in exports) + "\n")
    subprocess.run([objcopy, "--keep-global-symbols=" + str(keep), "--redefine-syms=" + str(rename), str(linked), str(isolated)], check=True)
    remaining = subprocess.check_output([nm, "--defined-only", "--extern-only", str(isolated)], text=True)
    if any(not line.split()[-1].startswith(core + "_retro_") for line in remaining.splitlines() if line.split()):
        raise SystemExit("Core isolation left unexpected global symbols")
    require_no_common_symbols([isolated], nm, "The isolated core object")
    return isolated
