#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Names the functions in a ProsperoEden crash report (headless/crash_report.h).

  symbolize-crash.py REPORT ELF_OR_MAP
  symbolize-crash.py --make-map ELF APP_VERSION OUTPUT.symmap.gz

REPORT is logs/crash-YYYYMMDD-HHMMSS.txt from a console. ELF is the unstripped executable of the
build that wrote it: build/headless-native/llvm-pie.elf right after a build, and for a release
the copy `make release` keeps (build/symbols/Nightshade-vX.Y.Z.elf). Every "eboot+0x..." in the
report is an offset into that file's code; the report is printed again with the function, file
and line after each one. A compact map names functions without the full ELF.

The addresses under "calls found on the stack" are where calls return to, so the function named
is the caller. The list comes from scanning the stack: the console cannot read its own code, so
it lists every value that points into the code with a "?". Those are checked here against the
ELF, and the ones that do not follow a call instruction are left out. A function that returned
earlier can still show up in the list.
"""
import bisect
import gzip
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile


CODE = set('TtWw')
LINE = re.compile(r'^([0-9a-fA-F]+)(?: ([0-9a-fA-F]+))? ([A-Za-z]) (.+)$')
BUILD_ID = re.compile(r'[0-9a-f]{40}')


def sections(data):
    """name -> (address, file offset, size) of an ELF64 file's sections."""
    if data[:6] != b'\x7fELF\x02\x01':
        raise ValueError('expected a little-endian 64-bit ELF file')
    shoff, = struct.unpack_from('<Q', data, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 0x3A)
    headers = [struct.unpack_from('<IIQQQQIIQQ', data, shoff + i * shentsize) for i in range(shnum)]
    names_at = headers[shstrndx][4]
    found = {}
    for name, _kind, _flags, address, offset, size, *_ in headers:
        end = data.index(b'\0', names_at + name)
        found[data[names_at + name:end].decode()] = (address, offset, size)
    return found


def elf_build_id(data, layout):
    _, at, size = layout.get('.note.gnu.build-id', (0, 0, 0))
    note = data[at:at + size]
    if len(note) == 36 and note[:16] == struct.pack('<III4s', 4, 20, 3, b'GNU\0'):
        return note[16:].hex()
    return None


def parse_nm(text):
    """[(address, size, name)] of the code symbols in an nm listing (-C -n -S), sorted."""
    symbols = []
    for line in text.splitlines():
        match = LINE.match(line.strip())
        if not match or match.group(3) not in CODE:
            continue
        symbols.append((int(match.group(1), 16), int(match.group(2), 16) if match.group(2) else 0,
                        match.group(4)))
    symbols.sort()
    return symbols


def app_version(value):
    value = value.removesuffix(' (Nightshade)')
    if re.fullmatch(r'\d+\.\d+\.\d+', value):
        major, minor, patch = value.split('.')
        return f'{int(major)}.{minor}.{patch}'
    return value


def make_map(elf, version, path):
    if not path.name.endswith('.symmap.gz'):
        raise ValueError('the symbol map filename must end in .symmap.gz')
    data = Path(elf).read_bytes()
    layout = sections(data)
    start, _, size = layout['.text']
    nm = tool('llvm-nm-18', 'llvm-nm', 'nm')
    listing = subprocess.run([nm, '-C', '-n', '-S', '--defined-only', elf], capture_output=True, text=True,
                             errors='replace', check=True).stdout
    symbols = [(address - start, length, name) for address, length, name in parse_nm(listing)
               if 0 < length and start <= address and address + length <= start + size]
    if not symbols:
        raise ValueError('no sized code symbols in .text, use the unstripped ELF')
    header = {'schema': 1, 'version': app_version(version), 'code_size': size,
              'build_id': elf_build_id(data, layout)}
    with tempfile.NamedTemporaryFile(dir=path.parent, prefix=path.name + '.', delete=False) as pending:
        temporary = Path(pending.name)
    try:
        with gzip.open(temporary, 'wt', encoding='utf-8') as file:
            file.write(json.dumps(header) + '\n')
            for address, length, name in symbols:
                file.write(f'{address:x} {length:x} {name}\n')
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


class SymbolMap:
    def __init__(self, path):
        self.addresses, self.ends, self.names, self.high_water = [], [], [], []
        with gzip.open(path, 'rt', encoding='utf-8') as file:
            header = json.loads(file.readline())
            self.version = header['version']
            self.size = header['code_size']
            self.build_id = header['build_id']
            if (header['schema'] != 1 or not isinstance(self.version, str) or not self.version or
                    type(self.size) is not int or self.size <= 0 or
                    (self.build_id is not None and not BUILD_ID.fullmatch(self.build_id))):
                raise ValueError('invalid symbol map header')
            for line in file:
                address, length, name = line.rstrip('\n').split(' ', 2)
                address, length = int(address, 16), int(length, 16)
                if not name or not 0 <= address < address + length <= self.size:
                    raise ValueError('symbol map contains an invalid range')
                if self.addresses and address < self.addresses[-1]:
                    raise ValueError('symbol map is out of order')
                self.addresses.append(address)
                self.ends.append(address + length)
                self.names.append(name)
                self.high_water.append(max(address + length, self.high_water[-1] if self.high_water else 0))
        if not self.addresses:
            raise ValueError('symbol map is empty')

    def name(self, offset):
        index = bisect.bisect_right(self.addresses, offset) - 1
        # If an inner label ends before the surrounding function, look back to the enclosing range.
        while index >= 0 and offset < self.high_water[index]:
            if offset < self.ends[index]:
                return self.names[index]
            index -= 1
        return ''


def after_call(code):
    """Whether the eight bytes that end at an address end with a call (as crash_report.cpp checks)."""
    if len(code) != 8:
        return False
    if code[3] == 0xE8:  # call rel32
        return True
    for length in (2, 3, 4, 6, 7):  # a call through a register or memory: FF /2
        at = code[8 - length:]
        if at[0] == 0xFF and at[1] & 0x38 == 0x10:
            return True
        if length >= 3 and at[0] & 0xF0 == 0x40 and at[1] == 0xFF and at[2] & 0x38 == 0x10:
            return True
    return False


def tool(*names):
    for name in names:
        if shutil.which(name):
            return name
    sys.exit('not found: ' + ' or '.join(names))


def report_build(report):
    stamp = re.match(r'ProsperoEden crash report\nversion: (.+) \(code size 0x([0-9a-f]+)\)\n', report)
    if not stamp:
        raise ValueError('not a ProsperoEden crash report')
    build_id = None
    if report.startswith('build-id: ', stamp.end()):
        build_id = report[stamp.end():].split('\n', 1)[0].removeprefix('build-id: ')
        if not BUILD_ID.fullmatch(build_id):
            raise ValueError('invalid report build ID')
    return app_version(stamp.group(1)), int(stamp.group(2), 16), build_id


def symbolize(report, artifact):
    version, reported_size, build_id = report_build(report)
    if artifact.endswith('.symmap.gz'):
        compact = SymbolMap(artifact)
        if compact.version != version:
            raise ValueError('report version does not match the symbol map')
        size = compact.size
        artifact_id = compact.build_id
        start = at = 0
        data = None
    else:
        compact = None
        data = Path(artifact).read_bytes()
        layout = sections(data)
        start, at, size = layout['.text']
        artifact_id = elf_build_id(data, layout)
    if reported_size != size:
        raise ValueError(f'report code size 0x{reported_size:x} does not match 0x{size:x} in the symbol file')
    if build_id is not None and artifact_id != build_id:
        raise ValueError('report build ID does not match the symbol file')
    if compact and build_id is None:
        print('WARNING: legacy report has no build ID. Confirm the map came from the exact build.\n', file=sys.stderr)
    in_calls = False
    dropped = 0
    kept = []      # (line, addresses to name)
    for line in report.splitlines():
        offsets = [int(value, 16) for value in re.findall(r'eboot\+0x([0-9a-f]+)', line)]
        if line.startswith('calls found on the stack'):
            in_calls = True
        elif not line.startswith('  '):
            in_calls = False
        call = in_calls and line.startswith('  eboot+') and len(offsets) == 1
        if call and line.endswith(' ?') and data is not None:
            if not (8 <= offsets[0] <= size and after_call(data[at + offsets[0] - 8:at + offsets[0]])):
                dropped += 1
                continue
            line = line[:-2]
        # A return address names the instruction after the call: one byte back is inside the call.
        relative = [offset - int(call) for offset in offsets]
        kept.append((line, [start + offset for offset in relative if 0 <= offset < size]))
    wanted = [address for _line, addresses in kept for address in addresses]
    names = []
    if compact:
        names = [compact.name(offset) for offset in wanted]
    elif wanted:
        symbolizer = tool('llvm-symbolizer-18', 'llvm-symbolizer')
        output = subprocess.run([symbolizer, '-e', artifact, '-f', '-C', '-i', '-p', *[hex(a) for a in wanted]],
                                capture_output=True, text=True, check=True).stdout
        names = [block.strip().replace('\n', ' ') for block in output.strip().split('\n\n')]
        if len(names) != len(wanted):  # no blank lines between answers: one answer per line
            names = [line.strip() for line in output.splitlines() if line.strip() and not line.startswith(' ')]
        assert len(names) == len(wanted), 'unexpected answer from ' + symbolizer
    named = iter(names)
    for line, addresses in kept:
        found = [name for _address in addresses if (name := next(named))]
        print(line + ('   ' + ' | '.join(found) if found else ''))
    if dropped:
        print(f'\n{dropped} stack values that point into the code but do not follow a call were left out.')


def main():
    try:
        if len(sys.argv) == 5 and sys.argv[1] == '--make-map':
            _, _, elf, version, path = sys.argv
            make_map(elf, version, Path(path))
        elif len(sys.argv) == 3:
            report = Path(sys.argv[1]).read_text(encoding='utf-8', errors='replace')
            symbolize(report, sys.argv[2])
        else:
            sys.exit(__doc__)
    except subprocess.CalledProcessError as error:
        sys.exit(f'{Path(error.cmd[0]).name} failed: {error.stderr.strip()[:300]}')
    except (OSError, EOFError, IndexError, KeyError, TypeError, ValueError, struct.error) as error:
        sys.exit(f'cannot symbolize crash: {error}')


if __name__ == '__main__':
    main()
