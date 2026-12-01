# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Export Make compiler commands from a freshly evaluated CMake toolchain."""
import json
from pathlib import Path
import subprocess
import tempfile


def export(toolchain: Path, output: Path, environment: dict) -> dict:
    # CMAKE_*_FLAGS_INIT is only consumed when a cache is first created. Reusing
    # one would silently retain the previous toolchain's sysroot/flags even when
    # --toolchain or its included files changed.
    with tempfile.TemporaryDirectory(prefix="toolchain-export-", dir=output) as temp:
        subprocess.run(["cmake", "-S", str(Path(__file__).parent / "retro-make"), "-B", temp,
                        "-DCMAKE_TOOLCHAIN_FILE=" + str(toolchain.resolve())], check=True, env=environment)
        return json.loads((Path(temp) / "compiler.json").read_text())
