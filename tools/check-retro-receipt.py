#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check native CMake receipt rejection against a real built core, without altering it."""
import argparse
import copy
import json
from pathlib import Path
import subprocess
import tempfile

root=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('build', type=Path)
args=parser.parse_args()
build=args.build.resolve(); receipt=json.loads((build/'build-receipt.json').read_text())
core=receipt['core']; assert receipt['platform']=='ps5'
pins=json.loads((root/'tools/retro-cores.json').read_text())['cores']
assert core in pins
with tempfile.TemporaryDirectory(prefix='nightshade-receipt-') as temp:
    base=Path(temp); project=base/'project'; fixture=base/'core'
    project.mkdir(); fixture.mkdir()
    for name in (core+'-native.o','source.tar'):
        (fixture/name).symlink_to(build/name)
    for name in pins[core].get('dependencies',{}):
        folder=fixture/'dependencies'/name; folder.mkdir(parents=True)
        (folder/'source.tar').symlink_to(build/'dependencies'/name/'source.tar')
    (project/'main.c').write_text('int main(void) { return 0; }\n')
    (project/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.19)\nproject(receipt_check C)\nadd_executable(eden-headless main.c)\ninclude("${PORT_ROOT}/headless/systems/cores.cmake")\n')
    cases=[('valid',copy.deepcopy(receipt),True)]
    for field in ('build_identity','native_object_sha256','source_archive_sha256','revision'):
        changed=copy.deepcopy(receipt); changed[field]='0'*64
        cases.append((field,changed,False))
    if core == 'mupen64plus_next':
        interpreter = 'NIGHTSHADE_PS5_INTERPRETER_ONLY=1'
        for label, configure in (
            ('missing-interpreter', [arg for arg in receipt['configure'] if arg != interpreter]),
            ('disabled-interpreter', [interpreter.replace('=1', '=0') if arg == interpreter else arg
                                      for arg in receipt['configure']]),
            ('duplicate-interpreter', [*receipt['configure'], interpreter]),
            ('conflicting-recompiler', [*receipt['configure'], 'WITH_DYNAREC=x86_64']),
        ):
            changed = copy.deepcopy(receipt)
            changed['configure'] = configure
            cases.append((label, changed, False))
    if receipt.get('patches'):
        changed=copy.deepcopy(receipt); changed['patches'][0]['sha256']='0'*64
        cases.append(('patch',changed,False))
        changed=copy.deepcopy(receipt); changed['patches'][0]['path']='different.patch'
        cases.append(('patch-path',changed,False))
        changed=copy.deepcopy(receipt); changed['patches'][0]['dependency']='different'
        cases.append(('patch-destination',changed,False))
        for index, patch in enumerate(receipt['patches']):
            if 'dependency' not in patch:
                continue
            changed=copy.deepcopy(receipt); changed['patches'][index]['dependency']='different'
            cases.append(('dependency-patch-destination',changed,False))
            changed=copy.deepcopy(receipt); del changed['patches'][index]['dependency']
            cases.append(('dependency-patch-destination-missing',changed,False))
            break
    modes = {
        'blastem': {'NIGHTSHADE_BLASTEM': '1'},
        'geolith': {'NIGHTSHADE_GEOLITH': '1'},
        'ppsspp': {'-DNIGHTSHADE_PSP_HOMEBREW': 'ON', '-DNIGHTSHADE_PSP_STATIC': 'ON',
                   '-DLIBRETRO_STATIC': 'ON'},
        'flycast': {
            '-DNIGHTSHADE_FLYCAST': 'ON', '-DLIBRETRO': 'ON', '-DLIBRETRO_STATIC': 'ON',
            '-DUSE_OPENGL': 'ON', '-DUSE_VULKAN': 'OFF', '-DUSE_GLES': 'OFF',
            '-DUSE_GLES2': 'OFF', '-DUSE_LUA': 'OFF', '-DENABLE_GDB_SERVER': 'OFF',
            '-DUSE_LIBCDIO': 'OFF',
        },
        'mednafen_saturn': {
            'NIGHTSHADE_SATURN': '1', 'WANT_JIT': '0', 'HAVE_OPENGL': '0',
            'HAVE_CDROM': '0', 'HAVE_CHD': '1', 'M68K_SPLIT_SWITCH': '1',
        },
    }
    for mode, value in modes.get(core, {}).items():
        expected = mode + '=' + value
        opposite = {'0': '1', '1': '0', 'ON': 'OFF', 'OFF': 'ON'}
        changed_mode = mode + '=' + opposite[value]
        original = receipt['configure']
        for label, configure in (
            ('missing-mode', [arg for arg in original if arg != expected]),
            ('incorrect-mode', [arg if arg != expected else changed_mode for arg in original]),
            ('duplicate-mode', [*original, expected]),
        ):
            changed = copy.deepcopy(receipt)
            changed['configure'] = configure
            cases.append((label + '-' + mode, changed, False))
        if mode.startswith('-D'):
            changed=copy.deepcopy(receipt)
            changed['configure'] = [*original, mode + ':BOOL=' + opposite[value]]
            cases.append(('typed-override-' + mode, changed, False))
    if receipt.get('dependencies'):
        name=next(iter(receipt['dependencies']))
        for field in ('revision','repository','source_archive_sha256'):
            changed=copy.deepcopy(receipt); changed['dependencies'][name][field]='wrong'
            cases.append(('dependency-'+field,changed,False))
        changed=copy.deepcopy(receipt); del changed['dependencies'][name]
        cases.append(('dependency-missing',changed,False))
        if 'submodule' in pins[core]['dependencies'][name]:
            changed=copy.deepcopy(receipt); changed['dependencies'][name]['submodule']='different/mount'
            cases.append(('dependency-submodule',changed,False))
            changed=copy.deepcopy(receipt); del changed['dependencies'][name]['submodule']
            cases.append(('dependency-submodule-missing',changed,False))
    for label, value, accept in cases:
        (fixture/'build-receipt.json').write_text(json.dumps(value))
        command=['cmake','-S',str(project),'-B',str(base/label),'-DPORT_ROOT='+str(root)]
        command += ['-DNIGHTSHADE_ENABLE_'+name.upper()+'='+('ON' if name==core else 'OFF') for name in pins]
        command += ['-DNIGHTSHADE_'+core.upper()+'_BUILD='+str(fixture)]
        result=subprocess.run(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
        if (result.returncode==0)!=accept:
            raise AssertionError(label+'\n'+result.stdout)
        print('PASS:',label,'accepted' if accept else 'rejected')
print('PASS: native inclusion accepts the real artifact chain and rejects altered receipts without changing source/build inputs')
