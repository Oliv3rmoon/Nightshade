# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the verified C achievement dependency for standalone host tests."""
import json
import os
from pathlib import Path
import subprocess

from retro_source import patched_snapshot, prepare


def achievement_objects(root, work, checkout, instrumentation=()):
    if not checkout.is_dir():
        raise SystemExit("The pinned rcheevos checkout must already exist for an offline test")
    pin = json.loads((root / "tools/achievement-dependency.json").read_text())
    output = Path(work) / "rcheevos"
    _, pristine = prepare(pin, checkout, output)
    source = patched_snapshot(pristine, pin["patches"], output, root)
    includes = ["-I" + str(source / path) for path in ("include", "src")]
    includes += ["-I" + str(root / path) for path in ("third_party", "third_party/libretro")]
    features = ["-DRC_HASH_NO_DISC", "-DRC_HASH_NO_ZIP", "-DRC_HASH_NO_ENCRYPTED"]
    upstream = [source / "src" / file for file in (
        "rc_client.c", "rc_compat.c", "rc_util.c", "rc_libretro.c", "rc_version.c",
        "rapi/rc_api_common.c", "rapi/rc_api_info.c", "rapi/rc_api_runtime.c", "rapi/rc_api_user.c",
        "rhash/hash.c", "rhash/hash_rom.c", "rhash/md5.c")]
    upstream += sorted((source / "src/rcheevos").glob("*.c"))
    objects = []
    for file in upstream:
        obj = Path(work) / ("achievement-" + file.stem + ".o")
        subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-Werror=implicit-function-declaration", "-g",
                        *features, *includes, *instrumentation, "-c", file, "-o", obj], check=True)
        objects.append(obj)
    return includes, objects
