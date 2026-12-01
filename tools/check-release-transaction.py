#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise local release replacement, rollback, and interrupted recovery."""
import os
from pathlib import Path
import subprocess
import tempfile

source = Path(__file__).resolve().parents[1] / "headless/update_check"
flags = ["-Wall", "-Wextra", "-Werror", "-O1"]
if os.environ.get("SYSTEMS_SANITIZE") == "1":
    flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]

with tempfile.TemporaryDirectory(prefix="nightshade-release-transaction-") as scratch:
    root = Path(scratch)
    binary = root / "check"
    objects = []
    for unit in ("self_update_sha256", "update_check"):
        compiled = root / f"{unit}.o"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", *flags, "-DUPDATE_CHECK_NO_NETWORK", "-c",
                        source / f"{unit}.c", "-o", compiled], check=True)
        objects.append(compiled)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", *flags,
                    "-DNIGHTSHADE_RELEASE_TRANSACTION_TEST", source / "release_transaction.cpp",
                    source / "release_transaction_check.cpp", *objects, "-o", binary], check=True)
    subprocess.run([binary, root], check=True, timeout=60)
