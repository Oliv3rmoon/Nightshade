#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the optional host import against disposable legacy folders."""
import errno
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

SCRIPT = Path(__file__).with_name("import-legacy-data.py")
SPEC = importlib.util.spec_from_file_location("nightshade_legacy_import", SCRIPT)
IMPORTER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(IMPORTER)
PROFILE = "AF" * 16
TITLE = "010000000000ABCD"
SAVE_PARENT = Path(*IMPORTER.USER_SAVE, PROFILE)
SAVE = SAVE_PARENT / TITLE
SETTINGS = Path(*IMPORTER.SETTINGS)
SANDBOX_SAVE = Path("eden-headless-g7", SAVE)


class LegacyImport(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="nightshade-legacy-check-")
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.source = self.root / "legacy"
        self.source.mkdir()
        self.destination = self.root / "new"
        self.destination.mkdir()

    def run_import(self, *args, status=0, message=None):
        result = subprocess.run(
            [sys.executable, str(SCRIPT), "--source", str(self.source),
             "--destination", str(self.destination), *args],
            capture_output=True, text=True, timeout=10,
        )
        self.assertEqual(result.returncode, status, (result.stdout, result.stderr))
        if message:
            self.assertIn(message, result.stdout + result.stderr)

    def write(self, relative, data):
        path = self.source / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def test_settings_plan_copy_and_keep_other_settings_private(self):
        source = self.write(SETTINGS, json.dumps({
            "version": 1,
            "audio": {"volume": 53, "menu_volume": True, "mute": False},
            "accessibility": {"large_text": True, "reduce_motion": "yes"},
            "controls": {"vibration": False, "vibration_strength": 75},
            "video": {"fps_overlay_corner": "top_right", "fps_overlay_size": "../outside"},
            "game_files": "/synthetic/path",
            "multiplayer": {"api_token": "synthetic"},
            "system": {"test_builds": True},
        }).encode())
        expected_source = source.read_bytes()
        self.run_import("--settings", message="Ready to copy 6 supported settings")
        self.assertEqual(list(self.destination.iterdir()), [])
        self.run_import("--settings", "--apply", message="Verified and copied 6")
        output = self.destination / SETTINGS
        self.assertEqual(json.loads(output.read_bytes()), {
            "version": 1,
            "audio": {"volume": 53, "mute": False},
            "accessibility": {"large_text": True},
            "controls": {"vibration": False, "vibration_strength": 75},
            "video": {"fps_overlay_corner": "top_right"},
        })
        self.assertEqual(source.read_bytes(), expected_source)
        self.run_import("--settings", "--apply", status=1, message="Destination already exists")
        self.assertEqual(list(output.parent.iterdir()), [output])

    def test_copied_sandbox_save_is_selected_and_verified(self):
        data = b"synthetic-save" * 100000
        original = self.write(SANDBOX_SAVE / "nested" / "slot.dat", data)
        self.write(SANDBOX_SAVE.with_name("0100000000000000") / "other.dat", b"other")
        (original.parent / "empty").mkdir()
        self.run_import("--save", PROFILE, TITLE, message="Ready to copy 1 save file from sandbox-copy")
        self.assertEqual(list(self.destination.iterdir()), [])
        self.run_import("--save", PROFILE, TITLE, "--apply", message="Verified and copied 1")
        output = self.destination / SAVE
        self.assertEqual((output / "nested" / "slot.dat").read_bytes(), data)
        self.assertTrue((output / "nested" / "empty").is_dir())
        self.assertEqual(original.read_bytes(), data)
        self.assertEqual(list(output.parent.iterdir()), [output])

    def test_ambiguous_layout_requires_selection(self):
        self.write(SAVE / "slot.dat", b"data")
        self.write(SANDBOX_SAVE / "slot.dat", b"sandbox")
        self.run_import("--save", PROFILE, TITLE, status=1, message="Choose one with --layout")
        self.run_import("--save", PROFILE, TITLE, "--layout", "data", "--apply")
        self.assertEqual((self.destination / SAVE / "slot.dat").read_bytes(), b"data")

    def test_links_special_files_and_destination_overlap_are_rejected(self):
        source = self.write(SAVE / "slot.dat", b"save")
        for kind in ("symlink", "hardlink", "fifo"):
            with self.subTest(kind=kind):
                invalid = source.with_name("invalid")
                if kind == "symlink":
                    invalid.symlink_to(source)
                elif kind == "hardlink":
                    os.link(source, invalid)
                else:
                    os.mkfifo(invalid)
                self.run_import("--save", PROFILE, TITLE, "--apply", status=1)
                self.assertEqual(list(self.destination.iterdir()), [])
                invalid.unlink()
        self.destination = self.source / "nested"
        self.destination.mkdir()
        self.run_import("--save", PROFILE, TITLE, "--apply", status=1, message="separate source and destination")

    def test_symlink_target_path_leaves_unrelated_folder_untouched(self):
        self.write(SETTINGS, b'{"audio":{"mute":true}}')
        unrelated = self.root / "unrelated"
        unrelated.mkdir()
        (self.destination / "config").symlink_to(unrelated, target_is_directory=True)
        self.run_import("--settings", "--apply", status=1)
        self.assertEqual(list(unrelated.iterdir()), [])

    def test_invalid_settings_are_rejected_before_destination_writes(self):
        for raw in (b'{"version":2}', b'{"audio":{"mute":true,"mute":false}}', b'{"game_files":"/synthetic"}'):
            with self.subTest(raw=raw):
                self.write(SETTINGS, raw)
                self.run_import("--settings", "--apply", status=1)
                self.assertEqual(list(self.destination.iterdir()), [])

    def test_save_commit_race_cannot_replace_an_empty_target(self):
        self.write(SAVE / "slot.dat", b"source")
        commit_new = IMPORTER.commit_new

        def concurrent_target(src, staging, dest, target):
            os.mkdir(target, dir_fd=dest)
            commit_new(src, staging, dest, target)

        parts = (*IMPORTER.USER_SAVE, PROFILE, TITLE)
        with IMPORTER.root_folder(self.source) as (src, _), IMPORTER.root_folder(self.destination) as (dest, _):
            with patch.object(IMPORTER, "commit_new", side_effect=concurrent_target):
                with self.assertRaises(OSError) as caught:
                    IMPORTER.save_import(src, parts, dest, parts, True)
            self.assertEqual(caught.exception.errno, errno.EEXIST)
        self.assertEqual(list((self.destination / SAVE).iterdir()), [])
        self.assertEqual(list((self.destination / SAVE_PARENT).iterdir()), [self.destination / SAVE])
        self.assertEqual((self.source / SAVE / "slot.dat").read_bytes(), b"source")

    def test_stage_digest_mismatch_does_not_publish_save(self):
        self.write(SAVE / "slot.dat", b"source")
        inventory = IMPORTER.inventory

        def copy_then_tamper(src, dest=None, depth=0):
            result = inventory(src, dest, depth)
            if dest is not None:
                os.unlink("slot.dat", dir_fd=dest)
                with IMPORTER.new_file(dest, "slot.dat") as output:
                    output.write(b"tamper")
            return result

        parts = (*IMPORTER.USER_SAVE, PROFILE, TITLE)
        with IMPORTER.root_folder(self.source) as (src, _), IMPORTER.root_folder(self.destination) as (dest, _):
            with patch.object(IMPORTER, "inventory", side_effect=copy_then_tamper):
                with self.assertRaisesRegex(ValueError, "SHA-256"):
                    IMPORTER.save_import(src, parts, dest, parts, True)
        self.assertEqual(list((self.destination / SAVE_PARENT).iterdir()), [])
        self.assertEqual((self.source / SAVE / "slot.dat").read_bytes(), b"source")


if __name__ == "__main__":
    unittest.main()
