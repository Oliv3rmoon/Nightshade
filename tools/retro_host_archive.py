# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the emulator's archive dependency for standalone host checks."""
import os
import subprocess


def archive_objects(root, work, architecture=None, *, zip=True, seven_zip=True):
    """Compile the native launcher's pinned archive libraries as C."""
    miniz = root / "third_party/miniz"
    flags = [os.environ.get("CC", "cc"), "-std=gnu11", "-O1", "-w"]
    if architecture:
        flags += ["-arch", architecture]
    if os.environ.get("SYSTEMS_SANITIZE") == "1":
        flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    sources = []
    if zip:
        sources.extend((miniz / (name + ".c"), ()) for name in ("miniz", "miniz_tdef", "miniz_tinfl", "miniz_zip"))
    if seven_zip:
        sdk = root / "third_party/lzma_sdk"
        features = ("-DZ7_EXTRACT_ONLY", "-DZ7_PPMD_SUPPORT")
        if os.environ.get("SYSTEMS_SANITIZE") == "1":
            # The SDK selects native unaligned integer loads on supported CPUs.
            features += ("-fno-sanitize=alignment",)
        sources.extend((path, features) for path in sorted(sdk.glob("*.c")))
    objects = []
    for source, features in sources:
        target = os.path.join(work, source.stem + ".o")
        subprocess.run([*flags, *features, "-c", str(source), "-o", target], check=True)
        objects.append(target)
    return objects
