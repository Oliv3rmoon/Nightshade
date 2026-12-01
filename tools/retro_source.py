#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Create and verify immutable Git source snapshots for pinned core dependencies."""
import hashlib
import json
from pathlib import Path
import re
import os
import posixpath
import subprocess
import tarfile
import shutil
import tempfile


def patch_identity(patch):
    """Bind a dependency patch to its destination, preserving older core identities."""
    dependency = patch.get('dependency')
    if dependency is not None and not re.fullmatch(r'[a-z][a-z0-9_-]*', dependency):
        raise SystemExit('Invalid core patch dependency: ' + str(dependency))
    return ('dependency:' + dependency + ':' if dependency is not None else '') + patch['sha256'] + '\n'


def dependency_identity(name, pin):
    submodule = pin.get('submodule')
    suffix = ':' + submodule if submodule is not None else ''
    return name + ':' + pin['revision'] + suffix + '\n'


def build_identity(pin):
    revision = pin['revision']
    patches = pin.get('patches', [])
    dependencies = pin.get('dependencies', {})
    if not patches and not dependencies:
        return revision
    chain = revision + '\n' + ''.join(patch_identity(patch) for patch in patches)
    chain += ''.join(dependency_identity(name, dependency) for name, dependency in sorted(dependencies.items()))
    return revision + '+' + hashlib.sha256(chain.encode()).hexdigest()[:16]


def matches_archive(archive, revision, sha256):
    with tarfile.open(archive, 'r:') as package:
        return package.pax_headers.get('comment') == revision and digest(archive) == sha256


def verify_host_assessment(root, name, library):
    """Check a developmental library and its matching archive inputs before running it."""
    manifest = json.loads((root / 'tools/retro-cores.json').read_text())
    pin = {**manifest['cores'], **manifest.get('host_assessments', {})}[name]
    library = library.resolve()
    build = library.parent.parent
    expected = {'core': name, 'platform': 'host', 'revision': pin['revision'],
                'build_identity': build_identity(pin), 'patches': pin.get('patches', [])}
    try:
        receipt = json.loads((build / 'build-receipt.json').read_text())
        valid = (all(receipt.get(field) == value for field, value in expected.items()) and
                 Path(receipt['library']).parts[-3:] == library.parts[-3:] and
                 receipt['library_sha256'] == digest(library) and
                 matches_archive(build / 'source.tar', pin['revision'], receipt['source_archive_sha256']))
        for patch in expected['patches']:
            valid = valid and patch['sha256'] == digest(root / patch['path'])
        dependencies = pin.get('dependencies', {})
        valid = valid and receipt['dependencies'].keys() == dependencies.keys()
        for dependency, source in dependencies.items():
            recorded = receipt['dependencies'][dependency]
            archive = build / 'dependencies' / dependency / 'source.tar'
            valid = valid and all(recorded.get(field) == value for field, value in source.items())
            valid = valid and matches_archive(archive, source['revision'], recorded['source_archive_sha256'])
        configure = receipt['configure']
        for option, value in pin['configure'].items():
            prefix = '-D' + option
            recorded = [arg for arg in configure if arg.startswith((prefix + '=', prefix + ':'))]
            valid = valid and recorded == [prefix + '=' + value]
    except (OSError, KeyError, TypeError, ValueError, AttributeError, tarfile.TarError):
        valid = False
    if not valid:
        raise SystemExit(name + ' host assessment requires its matching Nightshade build receipt and source archives')


def mount_submodule(checkout, core_revision, pin, destination, source):
    """Populate one empty pinned Git submodule in a disposable core tree."""
    mount = pin['submodule']
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]*(/[A-Za-z0-9][A-Za-z0-9_.-]*)*', mount):
        raise SystemExit('Invalid core submodule path: ' + mount)
    entry = subprocess.check_output(['git', '--literal-pathspecs', '-C', str(checkout),
                                     'ls-tree', '-z', core_revision, '--', mount])
    expected = ('160000 commit ' + pin['revision'] + '\t' + mount + '\0').encode()
    if entry != expected:
        raise SystemExit('Core submodule does not match its dependency pin: ' + mount)
    path = destination
    for part in Path(mount).parts:
        path = path / part
        if path.is_symlink() or not path.is_dir():
            raise SystemExit('Core submodule mount requires existing regular directories: ' + mount)
    if any(path.iterdir()):
        raise SystemExit('Core submodule mount contains files: ' + mount)
    shutil.copytree(source, path, dirs_exist_ok=True, symlinks=True,
                    ignore=lambda _, names: {'.nightshade-revision'} & set(names))


def snapshot_contents(folder):
    return {p.relative_to(folder).as_posix(): ('link', os.readlink(p)) if p.is_symlink()
            else ('file', digest(p)) for p in folder.rglob('*') if p.is_file() or p.is_symlink()}


def patched_snapshot(snapshot, patches, output, patch_root):
    """Apply pinned patches to a copy, preserving and verifying existing build inputs."""
    snapshot, output, patch_root = Path(snapshot), Path(output), Path(patch_root)
    for patch in patches:
        path = patch_root / patch['path']
        if not path.is_file() or digest(path) != patch['sha256']:
            raise SystemExit('Core patch differs from its pinned identity: ' + str(path))
    if not patches:
        return snapshot
    identity = hashlib.sha256(''.join(patch_identity(p) for p in patches).encode()).hexdigest()[:16]
    destination = output / ('patched-' + identity)
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='patch-', dir=output) as temporary:
        working = Path(temporary) / 'source'
        shutil.copytree(snapshot, working, symlinks=True)
        environment = dict(os.environ, GIT_CEILING_DIRECTORIES=str(output.resolve()))
        for patch in patches:
            subprocess.run(['git', 'apply', '--whitespace=error-all', str((patch_root / patch['path']).resolve())],
                           cwd=working, check=True, env=environment)
        expected = snapshot_contents(working)
        if not destination.exists():
            working.rename(destination)
    if snapshot_contents(destination) != expected:
        raise SystemExit('Patched dependency inputs changed; left unchanged: ' + str(destination))
    return destination


def digest(path):
    with Path(path).open('rb') as stream:
        result = hashlib.sha256()
        for block in iter(lambda: stream.read(1 << 20), b''):
            result.update(block)
        return result.hexdigest()


def prepare(pin, checkout, output):
    """Return an exact archive and verified source tree; never reset a checkout."""
    revision = pin['revision']
    if not re.fullmatch(r'[0-9a-f]{40}', revision):
        raise SystemExit('A core dependency requires a full immutable Git commit')
    checkout, output = Path(checkout).resolve(), Path(output).resolve()
    if not checkout.exists():
        checkout.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(['git', 'init', str(checkout)], check=True)
        subprocess.run(['git', '-C', str(checkout), 'remote', 'add', 'origin', pin['repository']], check=True)
        subprocess.run(['git', '-C', str(checkout), 'fetch', '--depth=1', 'origin', revision], check=True)
        subprocess.run(['git', '-C', str(checkout), 'checkout', '--detach', 'FETCH_HEAD'], check=True)
    actual = subprocess.check_output(['git', '-C', str(checkout), 'rev-parse', 'HEAD'], text=True).strip()
    if actual != revision:
        raise SystemExit('Dependency checkout differs from its pin; left unchanged: ' + str(checkout))
    output.mkdir(parents=True, exist_ok=True)
    archive, candidate = output/'source.tar', output/'source.expected.tar'
    subprocess.run(['git', '-C', str(checkout), 'archive', '--format=tar', '-o', str(candidate), revision], check=True)
    if archive.exists():
        if digest(archive) != digest(candidate):
            raise SystemExit('Dependency archive differs from its pin; left unchanged: ' + str(archive))
        candidate.unlink()
    else:
        candidate.rename(archive)
    snapshot = output/'source'
    marker = snapshot/'.nightshade-revision'
    if snapshot.exists() and (not marker.is_file() or marker.read_text().strip() != revision):
        raise SystemExit('Dependency snapshot differs from its pin; left unchanged: ' + str(snapshot))
    with tarfile.open(archive) as package:
        members = package.getmembers()
        for entry in members:
            path = Path(entry.name)
            if path.is_absolute() or '..' in path.parts or not (entry.isfile() or entry.isdir() or entry.issym()):
                raise SystemExit('Unsupported entry in dependency archive: ' + entry.name)
            if entry.issym():
                target = posixpath.normpath(posixpath.join(posixpath.dirname(entry.name), entry.linkname))
                if entry.linkname.startswith('/') or target == '..' or target.startswith('../'):
                    raise SystemExit('Dependency link leaves its source tree: ' + entry.name)
        links = {entry.name.rstrip('/') for entry in members if entry.issym()}
        for entry in members:
            if any(parent.as_posix() in links for parent in Path(entry.name).parents):
                raise SystemExit('Dependency archive writes through a link: ' + entry.name)
        if not snapshot.exists():
            snapshot.mkdir()
            package.extractall(snapshot)
            marker.write_text(revision + '\n')
        expected = {'.nightshade-revision'}
        for entry in members:
            if not (entry.isfile() or entry.issym()):
                continue
            expected.add(entry.name)
            path = snapshot/entry.name
            if entry.issym():
                if not path.is_symlink() or os.readlink(path) != entry.linkname:
                    raise SystemExit('Dependency link changed; left unchanged: ' + str(path))
                continue
            source = package.extractfile(entry)
            if path.is_symlink() or not path.is_file() or digest(path) != hashlib.sha256(source.read()).hexdigest():
                raise SystemExit('Dependency source changed; left unchanged: ' + str(path))
        actual = {p.relative_to(snapshot).as_posix() for p in snapshot.rglob('*') if p.is_file() or p.is_symlink()}
        if actual != expected:
            raise SystemExit('Unexpected files in dependency snapshot; left unchanged: ' + str(snapshot))
    return archive, snapshot
