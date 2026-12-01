#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Write the canonical rollback manifest of a staged release to stdout."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("app", type=Path, help="staged app directory with its installed file modes")
args = parser.parse_args()
app = args.app.absolute()
params = app / "sce_sys/param.json"
if any(path.is_symlink() for path in (app, params.parent, params)) or not params.is_file():
    parser.error("choose a staged release with a regular sce_sys/param.json")
with params.open("rb") as file:
    identity = file.read((64 << 10) + 1)
if len(identity) > 64 << 10:
    parser.error("sce_sys/param.json exceeds the supported size")
try:
    metadata = json.loads(identity)
    title, revision = metadata["titleId"], metadata["contentVersion"]
    if not isinstance(title, str) or not isinstance(revision, str) or "\0" in title + revision:
        raise ValueError
except (KeyError, TypeError, ValueError):
    parser.error("sce_sys/param.json does not name a release title and revision")

source = Path(__file__).resolve().parents[2] / "headless/update_check"
with tempfile.TemporaryDirectory(prefix="nightshade-release-manifest-") as temporary:
    scratch = Path(temporary)
    objects = []
    for unit in ("self_update_sha256", "update_check"):
        compiled = scratch / f"{unit}.o"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O1", "-DUPDATE_CHECK_NO_NETWORK", "-c",
                        source / f"{unit}.c", "-o", compiled], check=True)
        objects.append(compiled)
    binary = scratch / "make-manifest"
    tool = Path(__file__).with_name("release-rollback-manifest.cpp")
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-O1", "-I", source, tool,
                    source / "release_transaction.cpp", *objects, "-o", binary], check=True)
    subprocess.run([binary, app, title, revision], check=True)
