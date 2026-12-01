#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Review and copy a selected legacy Nightshade settings file or Switch save."""
import argparse
from contextlib import contextmanager
import ctypes
import errno
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import stat
import sys

DIRECTORY = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW
FILE = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK
SETTINGS = ("config", "prosperoeden.json")
USER_SAVE = ("user", "nand", "user", "save", "0000000000000000")
LAYOUTS = {
    "data": (SETTINGS, USER_SAVE),
    "sandbox-copy": (("prosperoeden", SETTINGS[-1]), ("eden-headless-g7", *USER_SAVE)),
}
MAX_SETTINGS_BYTES = 1024 * 1024


@contextmanager
def folder(root, parts, create=False):
    """Walk a relative directory path without following links."""
    current = os.dup(root)
    try:
        for name in parts:
            if create:
                try:
                    os.mkdir(name, mode=0o700, dir_fd=current)
                    os.fsync(current)
                except FileExistsError:
                    pass
            child = os.open(name, DIRECTORY, dir_fd=current)
            os.close(current)
            current = child
        yield current
    finally:
        os.close(current)


def identity(info):
    return info.st_dev, info.st_ino


@contextmanager
def root_folder(path):
    given = Path(path).expanduser().absolute()
    if ".." in given.parts:
        raise ValueError("Choose a source and destination without '..' components.")
    parts = given.parts[1:]
    # Standard macOS aliases for local temporary directories.
    if (sys.platform == "darwin" and parts and parts[0] in {"tmp", "var"}
            and os.path.islink("/" + parts[0])
            and os.readlink("/" + parts[0]) == "private/" + parts[0]):
        parts = ("private", *parts)
    current = os.open("/", DIRECTORY)
    ancestors = {identity(os.fstat(current))}
    try:
        for name in parts:
            child = os.open(name, DIRECTORY, dir_fd=current)
            os.close(current)
            current = child
            ancestors.add(identity(os.fstat(current)))
        yield current, ancestors
    finally:
        os.close(current)


@contextmanager
def ordinary_file(directory, name):
    expected = os.stat(name, dir_fd=directory, follow_symlinks=False)
    if not stat.S_ISREG(expected.st_mode) or expected.st_nlink != 1:
        raise ValueError(f"Expected a regular file with one link: {name}")
    fd = os.open(name, FILE, dir_fd=directory)
    with os.fdopen(fd, "rb") as source:
        before = os.fstat(source.fileno())
        if identity(before) != identity(expected) or before.st_nlink != 1:
            raise ValueError(f"File changed before reading: {name}")
        yield source
        after = os.fstat(source.fileno())
    if (before.st_size, before.st_mtime_ns, before.st_ctime_ns) != (
            after.st_size, after.st_mtime_ns, after.st_ctime_ns):
        raise ValueError(f"File changed during import: {name}")


def file_digest(source, output=None):
    checksum = hashlib.sha256()
    size = 0
    for block in iter(lambda: source.read(1024 * 1024), b""):
        checksum.update(block)
        size += len(block)
        if output is not None:
            output.write(block)
    return size, checksum.hexdigest()


@contextmanager
def new_file(directory, name):
    flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW
    with os.fdopen(os.open(name, flags, 0o600, dir_fd=directory), "wb") as output:
        yield output
        output.flush()
        os.fsync(output.fileno())


def inventory(directory, dest=None, depth=0):
    """Collect or copy the chosen save. Directory entries and bytes must all agree."""
    if depth > 64:
        raise ValueError("The save directory is nested more than 64 levels.")
    entries = {}
    for name in sorted(os.listdir(directory)):
        info = os.stat(name, dir_fd=directory, follow_symlinks=False)
        if stat.S_ISDIR(info.st_mode):
            if dest is not None:
                os.mkdir(name, mode=0o700, dir_fd=dest)
            with folder(directory, (name,)) as child:
                if dest is None:
                    entries[name] = inventory(child, depth=depth + 1)
                else:
                    with folder(dest, (name,)) as copied_child:
                        entries[name] = inventory(child, copied_child, depth + 1)
        elif stat.S_ISREG(info.st_mode):
            with ordinary_file(directory, name) as source:
                if dest is None:
                    entries[name] = file_digest(source)
                else:
                    with new_file(dest, name) as output:
                        entries[name] = file_digest(source, output)
        else:
            raise ValueError(f"Save contains a link or special file: {name}")
    if dest is not None:
        os.fsync(dest)
    return entries


def file_count(entries):
    return sum(file_count(entry) if isinstance(entry, dict) else 1 for entry in entries.values())


def reject_duplicate_fields(pairs):
    fields = {}
    for key, value in pairs:
        if key in fields:
            raise ValueError(f"Duplicate field in legacy settings: {key}")
        fields[key] = value
    return fields


def bounded_volume(value):
    return type(value) is int and 0 <= value <= 100


def toggle(value):
    return type(value) is bool


def settings_data(directory, name):
    with ordinary_file(directory, name) as source:
        raw = source.read(MAX_SETTINGS_BYTES + 1)
    if len(raw) > MAX_SETTINGS_BYTES:
        raise ValueError("The legacy settings file is larger than 1 MiB.")
    old = json.loads(raw, object_pairs_hook=reject_duplicate_fields)
    if not isinstance(old, dict) or type(old.get("version", 1)) is not int or old.get("version", 1) != 1:
        raise ValueError("Expected Nightshade settings format version 1.")
    fields = {
        "audio": {"volume": bounded_volume, "menu_volume": bounded_volume, "mute": toggle},
        "accessibility": {"large_text": toggle, "high_contrast": toggle, "reduce_motion": toggle},
        "controls": {
            "vibration": toggle,
            "vibration_strength": lambda value: type(value) is int and value in (25, 50, 75, 100),
        },
        "video": {
            "fps_overlay": toggle,
            "fps_overlay_colors": toggle,
            "fps_overlay_size": lambda value: value in ("regular", "medium", "large"),
            "fps_overlay_corner": lambda value: value in ("top_left", "top_right", "bottom_left", "bottom_right"),
        },
    }
    result = {"version": 1}
    for group, validators in fields.items():
        values = old.get(group)
        if isinstance(values, dict):
            safe = {key: values[key] for key, validate in validators.items() if key in values and validate(values[key])}
            if safe:
                result[group] = safe
    if len(result) == 1:
        raise ValueError("The legacy settings file contains no supported settings.")
    data = (json.dumps(result, indent=2, sort_keys=True) + "\n").encode("utf-8")
    return raw, data, sum(len(values) for key, values in result.items() if key != "version")


def commit_new(source, staging, destination, target):
    # A plain rename can overwrite an existing file or empty directory.
    libc = ctypes.CDLL(None, use_errno=True)
    if sys.platform == "darwin":
        rename, flags = libc.renameatx_np, 4  # RENAME_EXCL
    else:
        if not hasattr(libc, "renameat2"):
            raise ValueError("This Linux system cannot publish imports without overwriting.")
        rename, flags = libc.renameat2, 1    # RENAME_NOREPLACE
    rename.argtypes = [ctypes.c_int, ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_uint]
    rename.restype = ctypes.c_int
    if rename(source, os.fsencode(staging), destination, os.fsencode(target), flags) != 0:
        error = ctypes.get_errno()
        raise OSError(error, os.strerror(error), target)


def remove_tree(directory, name):
    with folder(directory, (name,)) as stage:
        for child in os.listdir(stage):
            if stat.S_ISDIR(os.stat(child, dir_fd=stage, follow_symlinks=False).st_mode):
                remove_tree(stage, child)
            else:
                os.unlink(child, dir_fd=stage)
    os.rmdir(name, dir_fd=directory)


@contextmanager
def staging_area(directory):
    name = ".nightshade-import-" + secrets.token_hex(12)
    os.mkdir(name, mode=0o700, dir_fd=directory)
    try:
        with folder(directory, (name,)) as staging:
            yield name, staging
    finally:
        # The name is gone if a verified save directory was published.
        try:
            remove_tree(directory, name)
        except FileNotFoundError:
            pass


def require_new_target(root, path):
    try:
        with folder(root, path[:-1]) as parent:
            os.stat(path[-1], dir_fd=parent, follow_symlinks=False)
    except FileNotFoundError:
        return
    raise FileExistsError(errno.EEXIST, "Destination already exists", "/".join(path))


def settings_import(src, src_path, dest, dest_path, apply):
    with folder(src, src_path[:-1]) as parent:
        raw, data, count = settings_data(parent, src_path[-1])
        if apply:
            with folder(dest, dest_path[:-1], create=True) as output:
                with staging_area(output) as (_, stage):
                    with new_file(stage, dest_path[-1]) as file:
                        file.write(data)
                    with ordinary_file(stage, dest_path[-1]) as file:
                        if file_digest(file) != (len(data), hashlib.sha256(data).hexdigest()):
                            raise ValueError("Settings failed verification after copying.")
                    with folder(src, src_path[:-1]) as current_source:
                        if settings_data(current_source, src_path[-1])[0] != raw:
                            raise ValueError("Legacy settings changed during import.")
                    commit_new(stage, dest_path[-1], output, dest_path[-1])
                    os.fsync(output)
    return f"{count} supported settings"


def save_import(src, src_path, dest, dest_path, apply):
    with folder(src, src_path) as source:
        expected = inventory(source)
        count = file_count(expected)
        if not count:
            raise ValueError("The selected save contains no files.")
        if apply:
            with folder(dest, dest_path[:-1], create=True) as parent:
                with staging_area(parent) as (stage_name, stage):
                    if inventory(source, stage) != expected or inventory(stage) != expected:
                        raise ValueError("The copied save failed SHA-256 verification.")
                    with folder(src, src_path) as current_source:
                        if identity(os.fstat(current_source)) != identity(os.fstat(source)) or inventory(current_source) != expected:
                            raise ValueError("The selected save changed during import.")
                    commit_new(parent, stage_name, parent, dest_path[-1])
                    os.fsync(parent)
    return f"{count} save file" if count == 1 else f"{count} save files"


def selected_layout(src, layout, is_settings, save_parts):
    candidates = []
    for name in (layout,) if layout else LAYOUTS:
        settings, save = LAYOUTS[name]
        path = settings if is_settings else (*save, *save_parts)
        try:
            with folder(src, path[:-1]) as parent:
                os.stat(path[-1], dir_fd=parent, follow_symlinks=False)
        except FileNotFoundError:
            continue
        candidates.append((name, path))
    if len(candidates) != 1:
        if candidates:
            raise ValueError("Both layouts contain the selection. Choose one with --layout.")
        raise ValueError("The selected legacy settings or save was not found.")
    return candidates[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, help="local copy of the legacy data or sandbox")
    parser.add_argument("--destination", required=True, help="local Nightshade destination data folder")
    parser.add_argument("--layout", choices=LAYOUTS, help="source layout, auto-detected when omitted")
    selection = parser.add_mutually_exclusive_group(required=True)
    selection.add_argument("--settings", action="store_true", help="select supported global preferences")
    selection.add_argument("--save", metavar=("PROFILE_ID", "TITLE_ID"), nargs=2, help="select one Switch save")
    parser.add_argument("--apply", action="store_true", help="copy verified data to the destination")
    args = parser.parse_args()
    if args.save and not all(re.fullmatch(f"[0-9A-Fa-f]{{{length}}}", part) for part, length in zip(args.save, (32, 16))):
        parser.error("--save expects a 32-digit hex profile ID and a 16-digit hex title ID")
    if sys.platform not in ("darwin", "linux"):
        parser.error("use this tool on macOS or Linux")
    try:
        with root_folder(args.source) as (src, src_ancestors), root_folder(args.destination) as (dest, dest_ancestors):
            if identity(os.fstat(src)) in dest_ancestors or identity(os.fstat(dest)) in src_ancestors:
                raise ValueError("Choose separate source and destination directories.")
            layout, source_path = selected_layout(src, args.layout, args.settings, args.save)
            target = SETTINGS if args.settings else (*USER_SAVE, *args.save)
            require_new_target(dest, target)
            operation = settings_import if args.settings else save_import
            selection = operation(src, source_path, dest, target, args.apply)
    except (OSError, ValueError, RecursionError) as error:
        parser.exit(1, f"Import stopped: {error}\n")
    if args.apply:
        print(f"Verified and copied {selection} from {layout} to {'/'.join(target)}.")
    else:
        print(f"Ready to copy {selection} from {layout} to {'/'.join(target)}. Run with --apply to copy.")


if __name__ == "__main__":
    main()
