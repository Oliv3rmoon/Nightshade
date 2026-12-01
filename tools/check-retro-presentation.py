#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the native core frontend's portable media, input, and history behavior."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="nightshade-presentation-") as temp:
    binary = Path(temp) / "check"
    command = [os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-g",
               "-I" + str(root / "third_party"), str(root / "headless/systems/presentation_check.cpp"), "-o", str(binary)]
    include = os.environ.get("JSON_INCLUDE")
    if include and include != "/usr/include":
        command += ["-isystem", include]
    if os.environ.get("SYSTEMS_SANITIZE") == "1":
        command += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    subprocess.run(command, check=True)
    subprocess.run([str(binary), str(Path(temp)/"data")], check=True)
