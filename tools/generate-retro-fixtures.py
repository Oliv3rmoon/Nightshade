#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Regenerate (or --check) the original GBA diagnostic's portable byte fixture."""
from pathlib import Path
import argparse
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--check", action="store_true")
args = parser.parse_args()
with tempfile.TemporaryDirectory(prefix="nightshade-gba-fixture-") as temp:
    folder = Path(temp)
    obj, elf, binary = (folder/name for name in ("diagnostic.o", "diagnostic.elf", "diagnostic.gba"))
    subprocess.run(["clang-18", "--target=armv4t-none-eabi", "-c", str(root/"fixtures/multisystem-gba.S"), "-o", str(obj)], check=True)
    subprocess.run(["ld.lld-18", "-Ttext=0x08000000", "-e", "_start", str(obj), "-o", str(elf)], check=True)
    subprocess.run(["llvm-objcopy-18", "-O", "binary", "--only-section=.text", str(elf), str(binary)], check=True)
    data = bytearray(binary.read_bytes())
    data[0xbd] = (-sum(data[0xa0:0xbd]) - 0x19) & 255
    text = "// SPDX-License-Identifier: GPL-3.0-or-later\n// Generated from fixtures/multisystem-gba.S by tools/generate-retro-fixtures.py.\n"
    text += "inline constexpr std::uint8_t kDiagnosticGBA[]{\n"
    for i in range(0, len(data), 16):
        text += "    " + ", ".join("0x%02x" % b for b in data[i:i+16]) + ",\n"
    text += "};\n"
    output = root/"headless/systems/diagnostic_gba.inc"
    if args.check:
        if not output.exists() or output.read_text() != text:
            raise SystemExit("GBA fixture differs from its assembly source; regenerate it")
    else:
        output.write_text(text)
    print("PASS: original GBA diagnostic fixture matches its assembly source")
