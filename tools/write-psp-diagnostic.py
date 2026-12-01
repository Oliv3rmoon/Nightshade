#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the original Signal Garden test program as a normal PSP ELF and PBP."""

import argparse
from pathlib import Path
import struct
import subprocess
import tempfile


def parameter_sfo():
    fields = {
        "BOOTABLE": 1,
        "CATEGORY": "MG",
        "DISC_ID": "NSPSP0001",
        "DISC_VERSION": "1.00",
        "PSP_SYSTEM_VER": "1.50",
        "TITLE": "Signal Garden",
    }
    records, keys, values = bytearray(), bytearray(), bytearray()
    for key, value in fields.items():
        fmt, data = (0x0404, struct.pack("<I", value)) if isinstance(value, int) else (
            0x0204, value.encode("ascii") + b"\0")
        padded = (len(data) + 3) & ~3
        records += struct.pack("<HHIII", len(keys), fmt, len(data), padded, len(values))
        keys += key.encode("ascii") + b"\0"
        values += data.ljust(padded, b"\0")
    keys += bytes(-len(keys) % 4)
    keys_at = 20 + len(records)
    return (struct.pack("<4sIIII", b"\0PSF", 0x00000101, keys_at, keys_at + len(keys), len(fields))
            + records + keys + values)


def pack_pbp(elf):
    params = parameter_sfo()
    data_psp = 40 + len(params)
    # PARAM.SFO, optional media, DATA.PSP, and optional DATA.PSAR.
    offsets = [40, *[data_psp] * 6, data_psp + len(elf)]
    return struct.pack("<4s9I", b"\0PBP", 0x00010000, *offsets) + params + elf


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--linker", default="ld.lld")
    args = parser.parse_args()
    source = Path(__file__).resolve().parents[1] / "headless" / "systems"
    args.output.mkdir(parents=True, exist_ok=True)
    elf_file = args.output / "signal-garden.elf"
    with tempfile.TemporaryDirectory(prefix="nightshade-psp-diagnostic-") as temp:
        obj = Path(temp) / "fixture.o"
        subprocess.run([args.clang, "--target=mipsel-none-elf", "-march=mips2", "-mabi=32", "-mno-abicalls",
                        "-G0", "-ffreestanding", "-fno-pic", "-fno-stack-protector", "-Os", "-Wall", "-Wextra",
                        "-Werror", "-c", str(source / "diagnostic_psp.c"), "-o", str(obj)], check=True)
        subprocess.run([args.linker, "-m", "elf32ltsmip", "-z", "max-page-size=4096", "-T",
                        str(source / "diagnostic_psp.ld"), "-o", str(elf_file), str(obj)], check=True)
    (args.output / "signal-garden.pbp").write_bytes(pack_pbp(elf_file.read_bytes()))


if __name__ == "__main__":
    main()
