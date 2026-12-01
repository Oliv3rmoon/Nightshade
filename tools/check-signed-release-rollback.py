#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise rollback selection and restoration using real Ed25519 receipts."""

import os
from pathlib import Path
import shlex
import subprocess
import tempfile

source = Path(__file__).resolve().parents[1] / "headless/update_check"
flags = ["-Wall", "-Wextra", "-Werror", "-O1"]
if os.environ.get("SYSTEMS_SANITIZE") == "1":
    flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
crypto = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "libcrypto"], text=True))

with tempfile.TemporaryDirectory(prefix="nightshade-signed-rollback-") as scratch:
    root = Path(scratch)
    binary = root / "check"
    objects = []
    for unit in ("self_update_sha256", "update_check"):
        compiled = root / f"{unit}.o"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", *flags, "-DUPDATE_CHECK_NO_NETWORK", "-c",
                        source / f"{unit}.c", "-o", compiled], check=True)
        objects.append(compiled)
    sources = [source / f"{name}.cpp" for name in ("release_transaction", "release_rollback", "release_rollback_check")]
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", *flags, *sources, *objects, *crypto, "-o", binary],
                   check=True)
    subprocess.run([binary, root], check=True, timeout=60)
