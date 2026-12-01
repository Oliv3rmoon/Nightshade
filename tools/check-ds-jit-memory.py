#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the actual melonDS JIT allocator with POSIX storage and mocked native allocation."""
import argparse,os,platform,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('source',type=Path,help='verified patched melonDS dependency snapshot')
a=p.parse_args()
if platform.system()!='Darwin' and platform.machine() not in ('x86_64','amd64'):
    p.error('requires an x86-64 host, or macOS with x86-64 execution available')
with tempfile.TemporaryDirectory(prefix='nightshade-ds-jit-') as folder:
    for native in (False,True):
        binary=Path(folder)/('native-mock' if native else 'posix')
        command=[os.environ.get('CXX','c++'),'-std=c++17','-Wall','-Wextra','-Werror','-g',
                 '-I'+str(a.source/'src'),str(a.source/'src/NightshadeJitMemory.cpp'),
                 str(root/'fixtures/multisystem-jit-memory.cpp'),'-o',str(binary)]
        if platform.system()=='Darwin':command+=['-arch','x86_64']
        else:command+=['-pthread','-lrt']
        if native:command+=['-DNIGHTSHADE_PS5=1']
        if os.environ.get('SYSTEMS_SANITIZE')=='1':command+=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
        subprocess.run(command,check=True)
        subprocess.run([str(binary)],check=True,timeout=30)
        print('PASS:', 'native allocation API adapter' if native else 'host allocation',flush=True)
