#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Create and verify immutable Git source snapshots for pinned core dependencies."""
import hashlib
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
    def contents(folder):
        return {p.relative_to(folder).as_posix(): ('link', os.readlink(p)) if p.is_symlink()
                else ('file', digest(p)) for p in folder.rglob('*') if p.is_file() or p.is_symlink()}
    with tempfile.TemporaryDirectory(prefix='patch-', dir=output) as temporary:
        working = Path(temporary) / 'source'
        shutil.copytree(snapshot, working, symlinks=True)
        environment = dict(os.environ, GIT_CEILING_DIRECTORIES=str(output.resolve()))
        for patch in patches:
            subprocess.run(['git', 'apply', '--whitespace=error-all', str((patch_root / patch['path']).resolve())],
                           cwd=working, check=True, env=environment)
        expected = contents(working)
        if not destination.exists():
            working.rename(destination)
    if contents(destination) != expected:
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
