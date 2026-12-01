#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the native frontend with Mesa and simulated PS5 devices, using a real core.

Build tools/launcher/preview.sh first; --ui-build reuses its graphics objects.
Requires Linux EGL/GL. This does not substitute for PS5 hardware qualification.
"""
from pathlib import Path
import argparse
import os
import subprocess
import tempfile

from retro_host_archive import archive_objects

root = Path(__file__).resolve().parents[1]
systems = {"mgba": ["gb", "sgb"], "fceumm": ["nes", "fds"], "mesen": ["vs"], "mesens": ["satellaview"],
           "bsnes": ["snes"], "melondsds": ["ds"], "swanstation": ["ps1"], "gearsystem": ["mastersystem", "gamegear"],
           "mupen64plus_next": ["n64"], "mednafen_vb": ["virtualboy"], "pokemini": ["pokemini"],
           "mednafen_pce": ["pcengine"], "gw": ["gamewatch"], "blastem": ["genesis", "segacd"],
           "geolith": ["neogeo"], "mednafen_saturn": ["saturn"], "flycast": ["dreamcast"]}
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("core", type=Path)
parser.add_argument("--core-id", choices=systems, default="mgba")
parser.add_argument("--system", choices=[system for supported in systems.values() for system in supported])
parser.add_argument("--ui-build", type=Path, required=True)
parser.add_argument("--output", type=Path, required=True)
parser.add_argument("--pce-disc", action="store_true", help="use an original PC Engine CUE and test firmware as the fixture")
parser.add_argument("--achievement-source", type=Path, help="check classic achievement menus with a pinned rcheevos checkout and local responses")
args = parser.parse_args()
system = args.system or systems[args.core_id][0]
if system not in systems[args.core_id]:
    parser.error("The selected system must belong to the selected core")
if args.pce_disc and args.core_id != "mednafen_pce":
    parser.error("--pce-disc requires the mednafen_pce core")
if args.achievement_source and (args.core_id != "fceumm" or system != "nes"):
    parser.error("--achievement-source requires the real FCEUmm NES fixture")
graphics = ["bidi", "draw_list", "font", "gl_batch", "gl_program", "harfbuzz", "system_fonts", "image"]
objects = [args.ui_build / "obj" / ("pe_gfx_" + name + ".cpp.o") for name in graphics]
if not args.core.is_file() or not all(p.is_file() for p in objects):
    parser.error("Build the host core and launcher preview first")
bindings = "api_version init deinit set_environment set_video_refresh set_audio_sample set_audio_sample_batch set_input_poll set_input_state get_system_info get_system_av_info set_controller_port_device load_game unload_game run reset serialize_size serialize unserialize get_memory_data get_memory_size".split()
if args.core_id in {"bsnes", "mesens"}:
    bindings.append("nightshade_save_files")
if args.core_id == "pokemini":
    bindings.append("nightshade_exit_save_ram")
with tempfile.TemporaryDirectory(prefix="nightshade-native-host-") as temp:
    binary = Path(temp) / "check"
    command = [os.environ.get("CXX", "c++"), "-x", "c++", "-std=c++20", "-g", "-Wall", "-Wextra",
               "-DGL_GLEXT_PROTOTYPES=1", "-DNIGHTSHADE_CORE_" + args.core_id.upper() + "=1"]
    command += ["-D" + args.core_id + "_retro_" + name + "=retro_" + name for name in bindings]
    command += ["-I" + str(root/p) for p in ["headless", "headless/prosperoeden", "third_party", "tools/launcher/stb"]]
    linked_achievements = []
    if args.achievement_source:
        from achievement_host import achievement_objects

        include, linked_achievements = achievement_objects(root, temp, args.achievement_source)
        command += ["-DNIGHTSHADE_ENABLE_ACHIEVEMENTS=1", *include]
        command += [str(root / "headless/systems" / name) for name in
                    ("achievement_session.cpp", "achievement_client.cpp", "achievement_http.cpp")]
    command += [str(root/p) for p in ["headless/systems/native_session_check.cpp", "headless/systems/catalog.cpp",
        "headless/systems/discovery.cpp", "headless/systems/library_roots.cpp",
        "headless/systems/retro_session.cpp", "headless/prosperoeden/pe/audio/mixer.cpp",
        "headless/prosperoeden/pe/platform/audio_out.cpp", "headless/update_check/self_update_sha256.c"]]
    command += [str(root / "headless/systems/rom_zip.cpp"), str(root / "headless/systems/rom_7z.cpp"), "-x", "none", *archive_objects(root, temp)]
    command += [*linked_achievements, *map(str, objects), str(args.core.resolve()),
                "-Wl,-rpath," + str(args.core.resolve().parent), "-lGL", "-lEGL", "-pthread", "-o", str(binary)]
    subprocess.run(command, check=True)
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="session-", dir=args.output) as fixtures:
        env = dict(os.environ, EGL_PLATFORM="surfaceless", LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe",
                   MESA_GL_VERSION_OVERRIDE="4.6", MESA_GLSL_VERSION_OVERRIDE="460")
        run = [str(binary), str(root/"headless/prosperoeden/ui/fonts/montserrat-medium.pefont"), fixtures, system]
        if args.pce_disc:
            run.append("--pce-disc")
        subprocess.run(run, env=env, check=True, timeout=60)
        for screenshot in Path(fixtures).glob("*.png"):
            (args.output/screenshot.name).write_bytes(screenshot.read_bytes())
