# SPDX-License-Identifier: GPL-3.0-or-later
"""Check that the mapped ELF segments of a signed native container are 16 KiB aligned,
and that the program image the console maps at start-up stays under its budget.

python3 -B tools/load_alignment.py PATH  prints the image size of an eboot.bin or ELF64 file
and exits 1 when it is malformed or over the budget."""
import os
import struct
import sys

NATIVE_MAGIC = bytes.fromhex("4f153d1d")


def check_load_alignment(data):
    """Check mapped ELF segments inside our native container, without unpacking."""
    if len(data) < 32 or data[:4] != bytes.fromhex("4f153d1d"):
        raise ValueError("Expected native container header")
    elf = 32 + struct.unpack_from("<H", data, 24)[0] * 32
    if elf + 64 > len(data) or data[elf:elf + 6] != b"\x7fELF\x02\x01":
        raise ValueError("Missing ELF64 little-endian header")
    table = elf + struct.unpack_from("<Q", data, elf + 32)[0]
    stride, count = struct.unpack_from("<HH", data, elf + 54)
    if stride != 56 or not count or table < elf + 64 or table + stride * count > len(data):
        raise ValueError("Invalid ELF program header table")
    loads = []
    for position in range(table, table + stride * count, stride):
        kind, flags, offset, address, _, size, memory, alignment = struct.unpack_from("<II6Q", data, position)
        if kind == 1 and flags:
            if alignment != 16384 or offset % 16384 or address % 16384 or size > memory:
                raise ValueError(f"Mapped segment is not 16 KiB aligned: offset={offset:#x}, address={address:#x}")
            loads.append(position)
    if not loads:
        raise ValueError("No mapped ELF segments")
    return loads


# The program image budget: how far apart the lowest and highest addresses of the loaded segments
# may be (.bss included), in MiB. It is not a measured PS5 limit; nobody has measured one.
# - The largest Nightshade image known to have run on a console is v1.012.001's PPSA64448/eboot.bin
#   (Nightshade-v1.012.001.zip, sha256 9504e5f9bce8b9b0eb3a3b607aef9541220ae4df4d766b72d0cacdec7a773a01):
#   its image spans 0x5822010 bytes, 88.1 MiB. A console crash report
#   for 01.012.001 (Oliv3rmoon/Nightshade#1, 2026-11-01) gives code size 0x296f150, which is
#   __eden_text_end in that release's symbols. v1.010.007's eboot.bin (eight console crash reports,
#   issue #1 and issue #4, all code size 0x276d670) spans 0x55addc8 bytes, 85.7 MiB.
# - Another PS5 emulator's app (premohq/PlayTendoh, commit 3bdea3d, 2026-11-10) reports an image of
#   about 353 MiB that ran and one of 503 MiB that restarted the console at start-up. That is one
#   console, measured their way, and not verified for Nightshade.
# The budget gives our proven 88.1 MiB 100% headroom: 176 MiB, about half of the largest image seen
# to run on any PS5. Raise it only after a larger build has run on a console, and record that here.
IMAGE_BUDGET_MIB = 176
# Growth over the proven image that is worth a warning (not a failure): nothing of ours that large
# has run on a console yet.
PROVEN_IMAGE_BYTES = 0x5822010
PROVEN_IMAGE_BUILD = "v1.012.001"
GROWTH_WARNING = 0.25
# For experiments: NIGHTSHADE_IMAGE_BUDGET_MIB=600 tools/build-package.sh ...
BUDGET_VARIABLE = "NIGHTSHADE_IMAGE_BUDGET_MIB"

PT_LOAD = 1
PT_SCE_RELRO = 0x61000010  # mapped by the PS5 loader like PT_LOAD
PT_SCE_VERSION = 0x6FFFFF01  # version records, stored after a container's last segment
PN_XNUM = 0xFFFF  # e_phnum's escape: the real count is section header 0's sh_info
MIB = 1 << 20


def image_size(data):
    """The program image of an ELF64 file, raw or inside our native container (eboot.bin).

    Reads the whole program header table wherever e_phoff puts it. Every PT_LOAD counts, whatever
    its flags (an over-estimate is the safe side for a budget), and so does PT_SCE_RELRO. Returns
    a dict: low and high (lowest p_vaddr, highest p_vaddr + p_memsz), span (high - low), memory
    (the sum of p_memsz), segments (how many were counted) and file (the size of data).
    Malformed or truncated input raises ValueError."""
    data = memoryview(data)
    elf, contained = 0, data[:4] == NATIVE_MAGIC
    if contained:
        # The layout ps5-native-tool writes (ps5-native-app-boilerplate's tooling/native/
        # self_container.cpp): a 0x20-byte header (u16 header size at 0x0c, u64 file size at
        # 0x10, u16 entry count at 0x18), 0x20-byte entries of four u64 (flags, file offset,
        # file size, memory size), then the ELF header and program headers. The segments'
        # contents are where the entries say, not at p_offset. After the last entry's contents
        # come the version records (the first PT_SCE_VERSION header's p_filesz bytes), and the
        # file is max(declared size, last entry end + that) long (sign(), self_container.cpp).
        if len(data) < 32:
            raise ValueError(f"Truncated native container: {len(data)} bytes")
        header_size, = struct.unpack_from("<H", data, 0x0C)
        declared, = struct.unpack_from("<Q", data, 0x10)
        entries, = struct.unpack_from("<H", data, 0x18)
        elf = 32 + entries * 32
        if not entries:
            raise ValueError("Native container has no segments")
        if elf > len(data):
            raise ValueError(f"Truncated native container: {entries} segment entries end at {elf:#x}, "
                             f"past the file's {len(data):#x} bytes")
        for index in range(entries):
            _, offset, size, _ = struct.unpack_from("<4Q", data, 32 + index * 32)
            if offset + size > len(data):
                raise ValueError(f"Truncated native container: segment entry {index} "
                                 f"({size:#x} bytes at {offset:#x}) ends at {offset + size:#x}, "
                                 f"past the file's {len(data):#x} bytes")
        if max(declared, header_size) > len(data):
            raise ValueError(f"Truncated native container: it declares {declared:#x} bytes and a "
                             f"{header_size:#x}-byte header, the file has {len(data):#x}")
        last_end = offset + size  # the last entry's, where sign() puts the version records
    header = data[elf:elf + 64]
    if len(header) < 64:
        raise ValueError(f"Truncated ELF header: {len(header)} of 64 bytes at offset {elf:#x}")
    if header[:4] != b"\x7fELF":
        raise ValueError(f"Not an ELF file: no ELF magic at offset {elf:#x}")
    if header[4] != 2:
        width = {1: "32-bit (ELFCLASS32)"}.get(header[4], f"class {header[4]}")
        raise ValueError(f"Not an ELF64 file: {width}; the PS5 loads ELF64 only")
    if header[5] != 1:
        raise ValueError(f"Not a little-endian ELF64 file (EI_DATA {header[5]})")
    table, = struct.unpack_from("<Q", header, 32)
    stride, count = struct.unpack_from("<HH", header, 54)
    if count == PN_XNUM:
        if contained:  # ps5-native-tool never writes it; the section headers are not in the container
            raise ValueError("e_phnum is PN_XNUM inside a native container, which carries no section headers")
        sections, = struct.unpack_from("<Q", header, 40)
        if not sections or elf + sections + 64 > len(data):
            raise ValueError("e_phnum is PN_XNUM but section header 0 is missing or truncated")
        count, = struct.unpack_from("<I", data, elf + sections + 44)
    if count == 0:
        raise ValueError("ELF has no program headers")
    if stride < 56:
        raise ValueError(f"ELF program header size is {stride} bytes, under ELF64's 56")
    if table < 64:
        raise ValueError(f"ELF program header table at {table:#x} overlaps the ELF header")
    end = elf + table + stride * count
    if end > len(data):
        raise ValueError(f"Truncated ELF program header table: {count} headers of {stride} bytes at "
                         f"{elf + table:#x} end at {end:#x}, past the file's {len(data):#x} bytes")
    low, high, memory, segments, version = None, 0, 0, 0, None
    for position in range(elf + table, end, stride):
        kind, _, offset, address, _, size, length, _ = struct.unpack_from("<II6Q", data, position)
        if kind == PT_SCE_VERSION and version is None:
            version = size
        if kind not in (PT_LOAD, PT_SCE_RELRO):
            continue
        where = f"segment at {address:#x} (program header {(position - elf - table) // stride})"
        if size > length:
            raise ValueError(f"Malformed {where}: p_filesz {size:#x} over p_memsz {length:#x}")
        if address + length > 1 << 64:
            raise ValueError(f"Malformed {where}: p_vaddr + p_memsz passes 2^64")
        if not contained and size and offset + size > len(data):
            raise ValueError(f"Truncated ELF: {where} needs bytes up to {offset + size:#x}, "
                             f"the file has {len(data):#x}")
        if not length:
            continue
        low = address if low is None else min(low, address)
        high = max(high, address + length)
        memory += length
        segments += 1
    if low is None:
        raise ValueError("ELF has no loaded segments (PT_LOAD with a memory size)")
    if contained and last_end + (version or 0) > len(data):
        raise ValueError(f"Truncated native container: its version records ({version:#x} bytes after the "
                         f"last segment, which ends at {last_end:#x}) end at {last_end + version:#x}, "
                         f"past the file's {len(data):#x} bytes")
    return {"low": low, "high": high, "span": high - low, "memory": memory,
            "segments": segments, "file": len(data)}


def image_budget(environ=os.environ):
    """The budget in bytes: IMAGE_BUDGET_MIB, or NIGHTSHADE_IMAGE_BUDGET_MIB when it is set."""
    value = environ.get(BUDGET_VARIABLE)
    if value is None or value == "":
        return int(IMAGE_BUDGET_MIB * MIB)
    try:
        mib = float(value)
    except ValueError:
        mib = 0
    if not mib > 0 or mib == float("inf"):
        raise ValueError(f"{BUDGET_VARIABLE}={value!r} is not a positive number of MiB")
    return int(mib * MIB)


def check_image_size(data, environ=os.environ):
    """Measure the image; return (sizes, report lines). Raise ValueError when it is over budget."""
    sizes = image_size(data)
    budget = image_budget(environ)
    source = f"{BUDGET_VARIABLE}" if environ.get(BUDGET_VARIABLE) else "tools/load_alignment.py"
    lines = [f"image span {sizes['span'] / MIB:.1f} MiB ({sizes['span']:#x}: {sizes['low']:#x} to "
             f"{sizes['high']:#x}, {sizes['segments']} loaded segments), memory sizes "
             f"{sizes['memory'] / MIB:.1f} MiB, file {sizes['file'] / MIB:.1f} MiB; "
             f"budget {budget / MIB:.1f} MiB ({source})"]
    if sizes["span"] > budget:
        raise ValueError(f"The program image spans {sizes['span'] / MIB:.1f} MiB ({sizes['span']} bytes), "
                         f"{sizes['span'] - budget} bytes over the {budget / MIB:.1f} MiB budget "
                         f"({budget} bytes, {source}). "
                         "Move large static tables (.bss) to the heap: llvm-nm-18 -S --size-sort "
                         "build/headless-native/llvm-pie.elf lists the largest.")
    if PROVEN_IMAGE_BYTES and sizes["span"] > PROVEN_IMAGE_BYTES * (1 + GROWTH_WARNING):
        lines.append(f"warning: the image is {sizes['span'] / PROVEN_IMAGE_BYTES - 1:.0%} larger than "
                     f"{PROVEN_IMAGE_BUILD}'s {PROVEN_IMAGE_BYTES / MIB:.1f} MiB, the largest known to "
                     f"have run on a console; run this build on one before it ships")
    return sizes, lines


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: python3 -B tools/load_alignment.py EBOOT_BIN_OR_ELF")
    try:
        with open(sys.argv[1], "rb") as file:
            _, report = check_image_size(file.read())
    except (OSError, ValueError) as error:
        sys.exit(f"{sys.argv[1]}: {error}")
    for line in report:
        print(f"{sys.argv[1]}: {line}")
