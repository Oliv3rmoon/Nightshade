#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise patched bsnes coroutine/ownership code on Linux x86-64 and inspect its PS5 ELF section.

The x86 host run tests the static System V backend, not PS5 console execution.
Source comes from the verified snapshot produced by build-retro-core.py.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import struct
import subprocess
import tempfile

root=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument("source",type=Path)
parser.add_argument("--native-object",type=Path,required=True)
args=parser.parse_args()
if platform.system()!="Linux" or platform.machine() not in ("x86_64","amd64"):
    parser.error("This check requires Linux x86-64; an ARM or macOS run does not qualify the static ELF backend")
pin=json.loads((root/"tools/retro-cores.json").read_text())["cores"]["bsnes"]
assert (args.source/".nightshade-revision").read_text().strip()==pin["revision"]
elf=args.native_object.read_bytes()
assert elf[:6]==b"\x7fELF\x02\x01" and struct.unpack_from("<H",elf,18)[0]==62
offset=struct.unpack_from("<Q",elf,40)[0]
stride,count,names=struct.unpack_from("<HHH",elf,58)
sections=[struct.unpack_from("<IIQQQQIIQQ",elf,offset+i*stride) for i in range(count)]
names_data=elf[sections[names][4]:sections[names][4]+sections[names][5]]
swap=[s for s in sections if names_data[s[0]:].split(b"\0",1)[0]==b".text.libco_swap"]
assert len(swap)==1 and swap[0][2]&4 and not swap[0][2]&1, "Swap must be executable and not writable"
actual=elf[swap[0][4]:swap[0][4]+swap[0][5]]
original=(args.source/"libco/amd64.c").read_text().split("/* ABI: SystemV */",1)[1].split("};",1)[0]
expected=bytes(int(b,16) for b in re.findall(r"0x([0-9a-f]{2})",original))
assert actual==expected, "Static instructions differ from upstream's System V swap"
print("PASS: PS5 swap section is executable, not writable, and byte-identical to upstream instructions",flush=True)
with tempfile.TemporaryDirectory(prefix="nightshade-coroutines-") as temporary:
    folder=Path(temporary);source=folder/"source"
    shutil.copytree(args.source,source)
    environment=dict(os.environ,GIT_CEILING_DIRECTORIES=str(folder))
    for patch in pin["patches"]:
        path=root/patch["path"]
        assert hashlib.sha256(path.read_bytes()).hexdigest()==patch["sha256"]
        subprocess.run(["git","apply","--whitespace=error-all",str(path)],cwd=source,env=environment,check=True)
    binary=folder/"check"
    subprocess.run([os.environ.get("CC","cc"),"-std=c11","-O2","-Wall","-Wextra","-DLIBCO_STATIC_TEXT=1",
                    "-I"+str(source/"libco"),str(root/"fixtures/multisystem-coroutines.c"),str(source/"libco/libco.c"),
                    "-o",str(binary)],check=True)
    subprocess.run([str(binary)],check=True,timeout=30)
    subprocess.run([os.environ.get("CXX","c++"),"-std=c++17","-O2","-I"+str(source),
                    str(root/"fixtures/multisystem-nall-lifetime.cpp"),"-o",str(binary)],check=True)
    subprocess.run([str(binary)],check=True,timeout=30)
