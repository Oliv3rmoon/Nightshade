# SPDX-License-Identifier: GPL-3.0-or-later
"""Canonical source archives for the optional Azahar development build."""
import hashlib
import tarfile


def archive_tree(source, output):
    def normalized(entry):
        entry.uid = entry.gid = entry.mtime = 0
        entry.uname = entry.gname = ""
        entry.mode = 0o755 if entry.isdir() or entry.mode & 0o111 else 0o644
        return entry

    with tarfile.open(fileobj=output, mode="w|", format=tarfile.PAX_FORMAT) as archive:
        archive.add(source, arcname="source", filter=normalized)


def source_tree_digest(source):
    class DigestWriter:
        def __init__(self):
            self.digest = hashlib.sha256()

        def write(self, data):
            self.digest.update(data)
            return len(data)

    output = DigestWriter()
    archive_tree(source, output)
    return output.digest.hexdigest()
