#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Host check of the program image budget (tools/load_alignment.py: image_size, check_image_size,
and the command tools/build-package.sh runs on every package's eboot.bin).

Builds small ELF64 files, raw and inside our native container, in a temporary directory. The
expected numbers come from the module's IMAGE_BUDGET_MIB and PROVEN_IMAGE_BYTES."""
from pathlib import Path
import os, runpy, struct, subprocess, sys, tempfile

root = Path(__file__).resolve().parents[1]
script = root / 'tools/load_alignment.py'
module = runpy.run_path(str(script))
image_size, check_image_size = module['image_size'], module['check_image_size']
MIB = 1 << 20
budget = int(module['IMAGE_BUDGET_MIB'] * MIB)
proven = module['PROVEN_IMAGE_BYTES']
warn_at = int(proven * (1 + module['GROWTH_WARNING']))
VARIABLE = 'NIGHTSHADE_IMAGE_BUDGET_MIB'
PT_LOAD, PT_DYNAMIC, PT_GNU_STACK, PT_SCE_RELRO, PT_SCE_VERSION = 1, 2, 0x6474E551, 0x61000010, 0x6FFFFF01
PAGE = 0x4000


def label(mib):
    """How check_image_size names a budget of mib MiB."""
    return f'{int(float(mib) * MIB) / MIB:.1f} MiB budget'


def elf(segments, phoff=64, xnum=False):
    """An ELF64 file. segments: (type, flags, vaddr, filesz, memsz[, offset]); contents follow the table."""
    count = len(segments)
    offset = -(-(phoff + 56 * count) // PAGE) * PAGE
    headers = b''
    for kind, flags, address, size, memory, *at in segments:
        headers += struct.pack('<II6Q', kind, flags, at[0] if at else offset, address, address, size, memory, PAGE)
        offset += 0 if at else -(-size // PAGE) * PAGE
    sections = offset if xnum else 0
    header = b'\x7fELF\x02\x01\x01' + bytes(9) + struct.pack(
        '<HHIQQQIHHHHHH', 3, 0x3E, 1, 0, phoff, sections, 0, 64, 56, 0xFFFF if xnum else count,
        64, 1 if xnum else 0, 0)
    data = bytearray(header.ljust(phoff, b'\0') + headers)
    data += bytes(offset - len(data))
    if xnum:  # section header 0 carries the real count in sh_info
        data += struct.pack('<IIQQQQIIQQ', 0, 0, 0, 0, 0, 0, 0, count, 0, 0)
    return bytes(data)


def container(data):
    """Our native container (eboot.bin) as ps5-native-tool lays it out (self_container.cpp sign()):
    a 0x20-byte header, one entry (flags, offset, size, size) per stored segment (PT_LOAD,
    PT_SCE_DYNLIBDATA, PT_SCE_RELRO, PT_SCE_COMMENT with contents), the ELF header and program
    headers, the contents (here: the ELF up to the last stored segment's end, so each entry
    points into its copy), then the first PT_SCE_VERSION header's p_filesz bytes, and no more."""
    phoff, = struct.unpack_from('<Q', data, 32)
    count, = struct.unpack_from('<H', data, 56)
    headers = [struct.unpack_from('<II6Q', data, phoff + 56 * i) for i in range(count)]
    stored = [(index, entry[2], entry[5]) for index, entry in enumerate(headers)
              if entry[5] and entry[0] in (PT_LOAD, 0x61000000, PT_SCE_RELRO, 0x6FFFFF00)]
    version = next((entry for entry in headers if entry[0] == PT_SCE_VERSION), None)
    version = data[version[2]:version[2] + version[5]] if version else b''
    prefix = 32 + 32 * len(stored)
    table = b''.join(struct.pack('<4Q', index << 20 | 0x2804, prefix + offset, size, size)
                     for index, offset, size in stored)
    contents = data[:stored[-1][1] + stored[-1][2]]
    header = bytearray(32)
    header[:4] = bytes.fromhex('4f153d1d')
    struct.pack_into('<HHQH', header, 0x0C, min(prefix + phoff + 56 * count, 0xFFFF), 0,
                     prefix + len(contents), len(stored))
    return bytes(header) + table + contents + version


def fails(data, needle, environ=None):
    try:
        check_image_size(data, {} if environ is None else environ)
    except ValueError as error:
        assert needle in str(error), (needle, str(error))
        return str(error)
    raise AssertionError(f'accepted, expected an error with {needle!r}')


def run(path, budget_mib=None):
    environ = {k: v for k, v in os.environ.items() if k != VARIABLE}
    if budget_mib is not None:
        environ[VARIABLE] = str(budget_mib)
    return subprocess.run([sys.executable, '-B', str(script), str(path)], env=environ,
                          capture_output=True, text=True)


# A normal program: text, read-only data, data with .bss, segments that are not loaded, and version
# records (0x226 bytes, as in v1.012.001's eboot.bin).
normal = [(PT_LOAD, 5, 0x0, 0x1234, 0x1234), (PT_LOAD, 4, 0x8000, 0x300, 0x300),
          (PT_SCE_RELRO, 4, 0xC000, 0x100, 0x100), (PT_LOAD, 6, 0x10000, 0x200, 0x3000000),
          (PT_DYNAMIC, 6, 0x10000, 0x100, 0x100), (PT_GNU_STACK, 6, 0, 0, 0),
          (PT_SCE_VERSION, 0, 0, 0x226, 0x226)]
data = elf(normal)
sizes = image_size(data)
assert sizes == {'low': 0, 'high': 0x3010000, 'span': 0x3010000, 'segments': 4, 'file': len(data),
                 'memory': 0x1234 + 0x300 + 0x100 + 0x3000000}, sizes
boxed = container(data)
assert image_size(boxed) == dict(sizes, file=len(boxed))
module['check_load_alignment'](boxed)  # the alignment check reads the same container
_, report = check_image_size(data, {})
assert len(report) == 1 and 'image span 48.1 MiB' in report[0], report
# The span runs from the lowest loaded address, not from 0.
assert image_size(elf([(PT_LOAD, 5, 0x400000, 0x10, 0x1000), (PT_LOAD, 6, 0x500000, 0, 0x2000)]))['span'] == 0x102000
# A PT_LOAD with no flags counts: ps5-native-tool's output ends with one (its dynamic-linking data).
flagless = elf(normal[:4] + [(PT_LOAD, 0, 0x3010000, 0x100, 0x1D7E58)])
assert image_size(flagless)['high'] == image_size(container(flagless))['high'] == 0x3010000 + 0x1D7E58
# A segment that stores no bytes may name any file offset.
assert image_size(elf([(PT_LOAD, 5, 0, 0x10, 0x10), (PT_LOAD, 6, 0x4000, 0, 0x8000, 1 << 40)]))['high'] == 0xC000
print(f'normal: {report[0]}')

# The program header table past the first 64 KiB, and more headers than e_phnum can hold.
far = elf([(PT_LOAD, 5, 0, 0x10, 0x10)] + [(0, 0, 0, 0, 0)] * 1500 + [(PT_LOAD, 6, 0x100000, 0, budget)],
          phoff=0x18000)
assert image_size(far)['span'] == 0x100000 + budget and image_size(container(far))['high'] == 0x100000 + budget
fails(far, f'over the {label(budget / MIB)}')
fails(container(far), f'over the {label(budget / MIB)}')
xnum = elf([(PT_LOAD, 5, 0, 0x10, 0x10)] + [(0, 0, 0, 0, 0)] * 70000 + [(PT_LOAD, 6, 0x200000, 0, 0x5000)],
           phoff=0x20000, xnum=True)
assert image_size(xnum)['high'] == 0x205000 and image_size(xnum)['segments'] == 2
xnum_boxed = bytearray(container(elf([(PT_LOAD, 5, 0, 0x10, 0x10)])))
struct.pack_into('<H', xnum_boxed, 64 + 56, 0xFFFF)  # e_phnum of the ELF after one entry
fails(bytes(xnum_boxed), 'PN_XNUM inside a native container')
print('far table: 1,502 headers at 0x18000 and 70,002 (PN_XNUM) at 0x20000 read to their last entry')

# Over the budget: the numbers are in the message. Under it: no error, and a warning past the growth.
over = elf([(PT_LOAD, 5, 0, 0x1000, 0x1000), (PT_LOAD, 6, 0x4000, 0x10, budget)])
message = fails(over, f'spans {(budget + 0x4000) / MIB:.1f} MiB ({budget + 0x4000} bytes), 16384 bytes over the '
                      f'{label(budget / MIB)} ({budget} bytes, tools/load_alignment.py)')
fails(container(over), f'over the {label(budget / MIB)}')
assert check_image_size(elf([(PT_LOAD, 6, 0, 0, budget)]), {})  # exactly the budget passes
under_span = min(budget, warn_at) // 2 // PAGE * PAGE
under = elf([(PT_LOAD, 5, 0, 0x1000, 0x1000), (PT_LOAD, 6, 0x4000, 0x10, under_span - 0x4000)])
_, report = check_image_size(under, {})
assert len(report) == 1 and f'image span {under_span / MIB:.1f} MiB' in report[0], report
grown = elf([(PT_LOAD, 6, 0, 0x10, warn_at + MIB)])
_, report = check_image_size(grown, {VARIABLE: str(2 * (warn_at + MIB) / MIB)})
assert len(report) == 2 and report[1].startswith(
    f'warning: the image is {(warn_at + MIB) / proven - 1:.0%} larger than {module["PROVEN_IMAGE_BUILD"]}'), report
# A fractional budget in the module works as well as one in the environment.
globals_ = check_image_size.__globals__
saved = globals_['IMAGE_BUDGET_MIB']
try:
    globals_['IMAGE_BUDGET_MIB'] = 100.5
    assert check_image_size(elf([(PT_LOAD, 6, 0, 0, 100 * MIB + MIB // 4)]), {})[1][0].endswith('budget 100.5 MiB (tools/load_alignment.py)')
    fails(elf([(PT_LOAD, 6, 0, 0, 100 * MIB + 3 * MIB // 4)]), f'over the 100.5 MiB budget ({100 * MIB + MIB // 2} bytes')
finally:
    globals_['IMAGE_BUDGET_MIB'] = saved
print(f'over budget: {message}')

# Malformed input is an error, never a pass.
for cut in (10, 63):
    fails(data[:cut], 'Truncated ELF header')
fails(data[:64 + 56 * 3 + 7], 'Truncated ELF program header table')
fails(elf([(PT_LOAD, 5, 0, 0x1000, 0x1000)])[:0x4800], 'Truncated ELF: segment at 0x0 (program header 0) needs bytes up to 0x5000')
entries, = struct.unpack_from('<H', boxed, 0x18)
prefix = 32 + 32 * entries
_, last_offset, last_size, _ = struct.unpack_from('<4Q', boxed, prefix - 32)
mid_contents = last_offset + last_size // 2
assert entries == 4 and len(boxed) == last_offset + last_size + 0x226
fails(boxed[:20], 'Truncated native container')
fails(boxed[:prefix - 8], f'Truncated native container: {entries} segment entries end at')
fails(boxed[:prefix + 64 + 100], 'Truncated native container: segment entry 0')  # inside the ELF's table
fails(boxed[:prefix + 64 + 56 * 7], 'Truncated native container: segment entry 0')  # just after the headers
fails(boxed[:mid_contents], 'Truncated native container: segment entry 3')  # inside the last contents
last_end = last_offset + last_size
for cut in (1, 0x226):  # the version records after the last segment: one byte short, or all of them
    fails(boxed[:-cut], f'Truncated native container: its version records (0x226 bytes after the last segment, '
                        f'which ends at {last_end:#x}) end at {last_end + 0x226:#x}, past the file\'s {len(boxed) - cut:#x} bytes')
long_declared = bytearray(boxed)
struct.pack_into('<Q', long_declared, 0x10, len(boxed) + 1)
fails(bytes(long_declared), f'it declares {len(boxed) + 1:#x} bytes')
empty = bytearray(boxed[:32]) + boxed[prefix:]
struct.pack_into('<H', empty, 0x18, 0)
fails(bytes(empty), 'Native container has no segments')
fails(elf([]), 'no program headers')
fails(elf([(PT_DYNAMIC, 6, 0, 0x10, 0x10)]), 'no loaded segments')
elf32 = b'\x7fELF\x01\x01\x01' + bytes(9) + struct.pack('<HHIIIIIHHHHHH', 2, 3, 1, 0, 52, 0, 0, 52, 32, 1, 40, 0, 0) \
    + struct.pack('<8I', PT_LOAD, 0, 0, 0, 0x10, 0x10, 5, 0x1000)
fails(elf32, 'Not an ELF64 file: 32-bit')
fails(b'MZ' + bytes(100), 'Not an ELF file')
fails(data[:5] + b'\x02' + data[6:], 'Not a little-endian')
fails(elf([(PT_LOAD, 6, 0, 0x2000, 0x1000)]), 'p_filesz 0x2000 over p_memsz 0x1000')
fails(elf([(PT_LOAD, 6, 0xFFFFFFFFFFFFF000, 0, 0x2000)]), 'passes 2^64')
bad_stride = bytearray(data)
struct.pack_into('<H', bad_stride, 54, 32)
fails(bytes(bad_stride), 'under ELF64\'s 56')
print('malformed: truncated header, table, contents and container (entries, contents, version records), PN_XNUM in a container, zero headers, '
      'no loads, ELF32, big-endian, bad sizes fail')

# NIGHTSHADE_IMAGE_BUDGET_MIB replaces the budget; nonsense in it is an error.
double = 2 * budget / MIB
assert check_image_size(over, {VARIABLE: str(double)})[1][0].endswith(f'budget {label(double)[:-7]} (NIGHTSHADE_IMAGE_BUDGET_MIB)')
half = under_span / MIB / 2
fails(under, f'over the {label(half)}', {VARIABLE: str(half)})
fractional = under_span / MIB - 0.5
fails(under, f'over the {label(fractional)} ({int(fractional * MIB)} bytes', {VARIABLE: str(fractional)})
for value in ('abc', '0', '-5', 'nan', 'inf'):
    fails(under, 'is not a positive number of MiB', {VARIABLE: value})
assert check_image_size(under, {VARIABLE: ''})[1][0].endswith(f'budget {label(budget / MIB)[:-7]} (tools/load_alignment.py)')

# The command tools/build-package.sh runs: numbers on stdout, and an exit status that stops the build.
with tempfile.TemporaryDirectory() as tmp:
    files = {}
    for name, content in (('under', container(under)), ('over', container(over)), ('cut', boxed[:150]),
                          ('cut-contents', boxed[:mid_contents]), ('cut-trailer', boxed[:-1]), ('elf32', elf32), ('none', elf([]))):
        files[name] = Path(tmp) / f'{name}.bin'
        files[name].write_bytes(content)
    result = run(files['under'])
    assert result.returncode == 0 and f'image span {under_span / MIB:.1f} MiB' in result.stdout and not result.stderr, result
    print(f'command: {result.stdout.strip().split(": ", 1)[1]}')
    result = run(files['over'])
    assert result.returncode == 1 and f'over the {label(budget / MIB)}' in result.stderr and not result.stdout, result
    assert run(files['over'], double).returncode == 0
    result = run(files['under'], half)
    assert result.returncode == 1 and f'over the {label(half)} ({int(half * MIB)} bytes, {VARIABLE})' in result.stderr, result
    for name in ('cut', 'cut-contents', 'cut-trailer', 'elf32', 'none'):
        result = run(files[name])
        assert result.returncode == 1 and not result.stdout and result.stderr, (name, result)
    assert run(Path(tmp) / 'missing.bin').returncode == 1
print('Image size: PASS span, flagless loads, a table past 64 KiB and PN_XNUM, over and under the budget '
      '(module and environment, fractional), the growth warning, truncated ELFs and containers, headerless '
      'and 32-bit files and the command')
