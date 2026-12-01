#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise Switch game-owner pause transitions with original worker fixtures."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--eden-headless", type=Path, help="built Nightshade null-renderer host executable")
parser.add_argument("--fixture", type=Path, help="original Nightshade core-lifecycle.nro")
args = parser.parse_args()
if bool(args.eden_headless) != bool(args.fixture):
    parser.error("Specify both --eden-headless and --fixture for the real Eden check.")

root = Path(__file__).resolve().parents[1]
main = (root / "headless/main.cpp").read_text(encoding="utf-8")
# The real loading and gameplay emergency shortcuts remain available until
# the renderer and engine can both prove safe suspension acknowledgments.
assert "if (pad->TakeReturnToMenu() || asked) {" in main
assert "bool leave = pad->TakeReturnToMenu();" in main
assert "if (leave || room_lost) {" in main
assert "system.Pause();" not in main
with tempfile.TemporaryDirectory(prefix="nightshade-switch-pause-") as temporary:
    binary = Path(temporary) / "check"
    instrumentation = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"] if os.environ.get("SYSTEMS_SANITIZE") == "1" else []
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
                    "-pthread", *instrumentation, root / "headless/switch_pause_check.cpp", "-o", binary], check=True)
    subprocess.run([binary], check=True, timeout=10)

    if args.eden_headless:
        work = Path(temporary)
        (work / "user").mkdir()
        receipt = subprocess.run(
            [args.eden_headless.resolve(), args.fixture.resolve()], cwd=work,
            env=dict(os.environ, EDEN_CHECK_SWITCH_OWNER_PAUSE="1"),
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=25,
        )
        print(receipt.stdout, end="")
        receipt.check_returncode()
        assert "EDEN_SWITCH_GUEST_TIMEOUT_CANCELLED" in receipt.stdout
        assert "EDEN_SWITCH_GUEST_SAFE_POINT_VERIFIED" in receipt.stdout
        assert "EDEN_SWITCH_DEFERRED_COMPOSITE_CANCELLED" in receipt.stdout
        assert "EDEN_SWITCH_DEFERRED_COMPOSITE_PRESENTED" in receipt.stdout
        assert "EDEN_SWITCH_RENDERER_TIMEOUT_CANCELLED" in receipt.stdout
        for trial in (1, 2):
            assert f"EDEN_SWITCH_OWNER_PAUSED pass={trial}" in receipt.stdout
            assert f"EDEN_SWITCH_OWNER_RESUMED pass={trial}" in receipt.stdout
        for stage in ("guest_exit_callback", "core_shutdown", "HEADLESS_COMPLETE"):
            assert f"{stage}\tPASS" in receipt.stdout
