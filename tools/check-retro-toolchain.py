#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Changing a Make core's toolchain or included flags must affect its next build."""
from pathlib import Path
import os
import tempfile
from retro_make_toolchain import export

with tempfile.TemporaryDirectory(prefix="nightshade-toolchain-check-") as temp:
    base = Path(temp)
    flags = base / "flags.cmake"
    first, second = base / "first.cmake", base / "second.cmake"
    first.write_text('include("${CMAKE_CURRENT_LIST_DIR}/flags.cmake")\n')
    second.write_text('set(CMAKE_C_FLAGS_INIT "-DSECOND_C=1")\nset(CMAKE_CXX_FLAGS_INIT "-DSECOND_CXX=1")\n')
    flags.write_text('set(CMAKE_C_FLAGS_INIT "-DFIRST_C=1")\nset(CMAKE_CXX_FLAGS_INIT "-DFIRST_CXX=1")\n')
    config = export(first, base, dict(os.environ))
    assert "-DFIRST_C=1" in config["CMAKE_C_FLAGS"] and "-DFIRST_CXX=1" in config["CMAKE_CXX_FLAGS"]
    config = export(second, base, dict(os.environ))
    assert "-DSECOND_C=1" in config["CMAKE_C_FLAGS"] and "-DFIRST_C" not in config["CMAKE_C_FLAGS"]
    assert "-DSECOND_CXX=1" in config["CMAKE_CXX_FLAGS"] and "-DFIRST_CXX" not in config["CMAKE_CXX_FLAGS"]
    flags.write_text('set(CMAKE_C_FLAGS_INIT "-DUPDATED_C=1")\nset(CMAKE_CXX_FLAGS_INIT "-DUPDATED_CXX=1")\n')
    config = export(first, base, dict(os.environ))
    assert "-DUPDATED_C=1" in config["CMAKE_C_FLAGS"] and "-DSECOND_C" not in config["CMAKE_C_FLAGS"]
    assert "-DUPDATED_CXX=1" in config["CMAKE_CXX_FLAGS"] and "-DSECOND_CXX" not in config["CMAKE_CXX_FLAGS"]
    assert first.is_file() and second.is_file() and flags.is_file()
print("PASS: changed toolchains and included flags are re-evaluated without stale Make compiler commands")
