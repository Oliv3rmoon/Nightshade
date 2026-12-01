#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Host check of the launcher's sounds under fast navigation (headless/prosperoeden/pe/audio).

Builds headless/mixer_check.cpp with the mixer, the sound bank and the WAV reader, warnings as
errors, and runs it on the shipped ui/sounds. (The check stays out of pe/audio: the launcher
previews build every .cpp there.) It renders the mixer directly and measures what comes out:
- a navigation cue repeated every 90-110 ms restarts instead of stacking: at most two live voices
  (the new one and the one fading out) and a peak near one cue's; with a 400 ms synthetic sound for
  every cue, exactly focus, page, slider, toggle, open and back restart and the others overlap;
- a restart sample by sample: the old instance plays on beside the new one and falls in a straight
  line to silence over 240 frames, leaving the new one at its start level;
- a cue posted twice in one launcher frame gives exactly the samples of posting it once;
- a voice taken for a new sound, with all 32 sounding, fades out: no sample-to-sample step over
  32 LSB (-60 dBFS) where it stops, and with 12 new sounds in one grain (more than the 8 spare
  slots) all 12 are heard; a voice taken partway through its fade does not step either, and one
  that put infinity or NaN in the mix does not stay in it;
- stop_all and stop_all_fenced end every voice, fading ones too, before the clips are freed, and
  the mix is silent from the stop;
- the soft limiter and the +-3 % pitch variation still work.

usage: tools/check-mixer.py
CXX names another compiler; MIXER_SANITIZE=1 builds under the address and undefined-behaviour
sanitizers.
"""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
launcher = root / "headless/prosperoeden"
with tempfile.TemporaryDirectory(prefix="nightshade-mixer-") as temp:
    binary = Path(temp) / "check"
    command = [os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-g",
               "-I" + str(launcher)]
    if os.environ.get("MIXER_SANITIZE") == "1":
        command += ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"]
    else:
        command += ["-O2"]
    command += [str(root / "headless/mixer_check.cpp")]
    command += [str(launcher / "pe/audio" / name) for name in ["mixer.cpp", "sounds.cpp", "wav.cpp"]]
    subprocess.run([*command, "-o", str(binary)], check=True)
    result = subprocess.run([str(binary), str(launcher / "ui/sounds"), temp], timeout=120)
raise SystemExit(result.returncode)
