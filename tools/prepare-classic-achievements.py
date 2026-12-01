#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare an immutable copy of the classic achievement dependency."""
import argparse
import json
from pathlib import Path

from retro_source import patched_snapshot, prepare


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--checkout", type=Path, required=True, help="local pinned rcheevos Git checkout")
    parser.add_argument("--output", type=Path, required=True, help="directory for the verified snapshot and source archive")
    parser.add_argument("--fetch", action="store_true", help="fetch the pin if the local checkout is missing")
    args = parser.parse_args()
    if not args.fetch and not args.checkout.is_dir():
        parser.error("the rcheevos checkout is missing; prepare it with --fetch before configuring a build")
    pin = json.loads((root / "tools/achievement-dependency.json").read_text())
    _, source = prepare(pin, args.checkout, args.output)
    if not (source / pin["license_file"]).is_file():
        parser.error("the source snapshot is missing its license")
    print(patched_snapshot(source, pin["patches"], args.output, root).resolve())


if __name__ == "__main__":
    main()
