#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check launcher navigation input: one step per stick push, repeats on a steady beat while held."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
launcher = root / "headless/prosperoeden"
with tempfile.TemporaryDirectory(prefix="nightshade-radio-input-") as temp:
    binary = Path(temp) / "check"
    # radio_input_check.c includes radio_input.c, so the launcher's input code is compiled as it is,
    # against stubbed PS5 pad calls and a clock the check sets.
    command = [os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-g",
               "-I" + str(launcher)]
    if os.environ.get("SYSTEMS_SANITIZE") == "1":
        command += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    command += [str(launcher / "radio_input_check.c")]
    subprocess.run([*command, "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=60)
