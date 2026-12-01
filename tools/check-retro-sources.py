#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise pinned-source reconstruction and preservation using disposable Git repos."""
from pathlib import Path
import subprocess
import tarfile
import tempfile
from retro_source import build_identity, mount_submodule, prepare, digest, patched_snapshot, patch_identity

def git(folder, *args):
    return subprocess.check_output(['git', '-C', str(folder), *args], text=True).strip()

def refuse(fn):
    try:
        fn()
    except SystemExit:
        return
    raise AssertionError('Changed/unsupported input was accepted')

with tempfile.TemporaryDirectory(prefix='nightshade-sources-') as temp:
    base=Path(temp); repo=base/'repo'; repo.mkdir()
    git(repo,'init','-q'); git(repo,'config','user.name','Source fixture'); git(repo,'config','user.email','source@example.invalid')
    (repo/'code.txt').write_text('committed source\n')
    (repo/'fixture').mkdir(); (repo/'fixture/input').symlink_to('../code.txt')
    git(repo,'add','.'); git(repo,'commit','-qm','Original fixture')
    revision=git(repo,'rev-parse','HEAD'); pin={'revision':revision,'repository':str(repo)}
    (repo/'code.txt').write_text('uncommitted work must remain\n')
    first=base/'build'; archive, source=prepare(pin,repo,first)
    assert (source/'code.txt').read_text()=='committed source\n'
    assert (source/'fixture/input').read_text()=='committed source\n'
    assert (repo/'code.txt').read_text()=='uncommitted work must remain\n'
    assert prepare(pin,repo,first)==(archive,source)
    patch_file=base/'change.patch'
    patch_file.write_text('--- a/code.txt\n+++ b/code.txt\n@@ -1 +1 @@\n-committed source\n+patched source\n')
    patch={'path':patch_file.name,'sha256':digest(patch_file),'dependency':'fixture'}
    patched=patched_snapshot(source,[patch],first,base)
    assert (patched/'code.txt').read_text()=='patched source\n'
    assert (patched/'fixture/input').is_symlink()
    assert (patched/'fixture/input').read_text()=='patched source\n'
    assert (source/'code.txt').read_text()=='committed source\n'
    assert patched_snapshot(source,[patch],first,base)==patched
    assert patch_identity(patch)!=patch_identity(dict(patch,dependency='other'))
    (patched/'code.txt').write_text('preserve changed patched source\n')
    refuse(lambda:patched_snapshot(source,[patch],first,base))
    assert (patched/'code.txt').read_text()=='preserve changed patched source\n'
    patch_file.write_text(patch_file.read_text()+'modified patch')
    refuse(lambda:patched_snapshot(source,[patch],first,base))
    core=base/'core'; core.mkdir()
    git(core,'init','-q'); git(core,'config','user.name','Source fixture'); git(core,'config','user.email','source@example.invalid')
    git(core,'update-index','--add','--cacheinfo',f'160000,{revision},ext/fixture')
    git(core,'commit','-qm','Pin fixture as a submodule')
    core_revision=git(core,'rev-parse','HEAD')
    core_tar=base/'core.tar'; assembly=base/'assembly'; assembly.mkdir()
    git(core,'archive','--format=tar','-o',str(core_tar),core_revision)
    with tarfile.open(core_tar) as package:
        package.extractall(assembly)
    mounted=assembly/'ext/fixture'
    submodule=dict(pin,submodule='ext/fixture')
    refuse(lambda:mount_submodule(core,core_revision,dict(submodule,revision='0'*40),assembly,source))
    refuse(lambda:mount_submodule(core,core_revision,dict(submodule,submodule='../outside'),assembly,source))
    assert not list(mounted.iterdir())
    mount_submodule(core,core_revision,submodule,assembly,source)
    assert (mounted/'fixture/input').is_symlink()
    assert (mounted/'fixture/input').read_text()=='committed source\n'
    assert not (mounted/'.nightshade-revision').exists()
    refuse(lambda:mount_submodule(core,core_revision,submodule,assembly,source))
    assert (mounted/'code.txt').read_text()=='committed source\n'
    assert build_identity(dict(pin,dependencies={'fixture': pin})) != build_identity(dict(pin,dependencies={'fixture': submodule}))
    second_archive,_=prepare(pin,base/'fresh-checkout',base/'rebuild')
    assert digest(archive)==digest(second_archive)
    (source/'code.txt').write_text('modified snapshot\n')
    refuse(lambda:prepare(pin,repo,first)); assert (source/'code.txt').read_text()=='modified snapshot\n'
    (source/'code.txt').write_text('committed source\n')
    (source/'unexpected.txt').write_text('keep me')
    refuse(lambda:prepare(pin,repo,first)); assert (source/'unexpected.txt').read_text()=='keep me'
    (source/'unexpected.txt').unlink()
    (source/'fixture/input').unlink(); (source/'fixture/input').symlink_to('../other.txt')
    refuse(lambda:prepare(pin,repo,first)); assert (source/'fixture/input').readlink()==Path('../other.txt')
    (source/'fixture/input').unlink(); (source/'fixture/input').symlink_to('../code.txt')
    archive.write_bytes(b'altered archive')
    refuse(lambda:prepare(pin,repo,first)); assert archive.read_bytes()==b'altered archive'
    (repo/'escape').symlink_to('../outside')
    git(repo,'add','.'); git(repo,'commit','-qm','Out of tree link')
    refuse(lambda:prepare(pin,repo,base/'stale'))
    assert git(repo,'rev-parse','HEAD')!=revision
    escape_pin={'revision':git(repo,'rev-parse','HEAD'),'repository':str(repo)}
    refuse(lambda:prepare(escape_pin,repo,base/'escape-build'))
    assert not (base/'outside').exists()
    refuse(lambda:prepare({'revision':'main','repository':str(repo)},repo,base/'moving'))
print('PASS: offline source reconstruction, pinned dependency patches and submodule mounts, relative symlinks, exact archives, immutable commits and preservation of changed checkouts/snapshots/archives')
