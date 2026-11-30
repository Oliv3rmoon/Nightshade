#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check gpu-stall-timeout.txt (headless/gpu_stall_timeout.h, headless/main.cpp).

The file in the app's folder gives Belladonna's stall threshold in seconds; the app hands it to
the driver as RADV_PS5_STALL_TIMEOUT_MS. This compiles the header's parser and checks whole
seconds, spaces and line ends, clamping to the driver's bounds and refusals, then that main.cpp
sets the variable from the parsed seconds and reports both outcomes in the launch report. With
the Belladonna checkout beside this repository (../belladonna), the bounds must be the driver's.
"""
from pathlib import Path
import os, re, subprocess, tempfile

root = Path(__file__).resolve().parents[1]
header = (root / 'headless/gpu_stall_timeout.h').read_text()
main = (root / 'headless/main.cpp').read_text()

assert '#include "gpu_stall_timeout.h"' in main
start = main.index('if (std::ifstream stall_file{Eden::AppFile(Eden::GpuStallTimeout::kFile)})')
block = main[start:main.index('#ifdef EDEN_DEV_VULKAN', start)]
assert 'Eden::GpuStallTimeout::ParseSeconds(text)' in block
assert 'setenv(Eden::GpuStallTimeout::kVariable, Eden::GpuStallTimeout::Milliseconds(*seconds).c_str(), 1)' in block
assert block.count('Eden::Report("launch"') == 2, 'both a used and a refused file are reported'
# Before the renderer is chosen, so before any Vulkan device exists.
assert start < main.index('Eden::Report("launch", Eden::BackendName(backend));')

driver = root.parent / 'belladonna/src/amd/vulkan/winsys/ps5/radv_ps5_winsys.c'
if driver.is_file() and 'RADV_PS5_STALL_TIMEOUT_MS' in driver.read_text():
    text = driver.read_text()
    low = int(re.search(r'#define RADV_PS5_STALL_MIN_MS UINT64_C\((\d+)\)', text)[1])
    high = int(re.search(r'#define RADV_PS5_STALL_MAX_MS UINT64_C\((\d+)\)', text)[1])
    assert f'kMinSeconds = {low // 1000};' in header and f'kMaxSeconds = {high // 1000};' in header, \
        'the bounds differ from the driver'
    assert 'getenv("RADV_PS5_STALL_TIMEOUT_MS")' in text
    print(f'GPU stall timeout: bounds match Belladonna ({low}-{high} ms)')

code = r'''
#include "gpu_stall_timeout.h"
#include <cassert>
#include <cstdio>
using namespace Eden::GpuStallTimeout;
int main() {
    assert(ParseSeconds("30") == 30u);
    assert(ParseSeconds("30\n") == 30u);
    assert(ParseSeconds("  45 \r\n") == 45u);
    assert(ParseSeconds("2") == 2u && ParseSeconds("120") == 120u);
    assert(ParseSeconds("0") == kMinSeconds && ParseSeconds("1") == kMinSeconds);
    assert(ParseSeconds("121") == kMaxSeconds);
    assert(ParseSeconds("99999999999999999999999") == kMaxSeconds);
    assert(!ParseSeconds("") && !ParseSeconds(" \n"));
    assert(!ParseSeconds("30s") && !ParseSeconds("1.5") && !ParseSeconds("-5") && !ParseSeconds("3 0"));
    assert(Milliseconds(30) == "30000" && Milliseconds(kMaxSeconds) == "120000");
    std::puts("gpu stall timeout: PASS");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'gpu-stall-timeout'
    subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++20', '-Wall', '-Wextra', '-Werror', '-I',
                    str(root / 'headless'), '-x', 'c++', '-', '-o', str(exe)], input=code, text=True, check=True)
    subprocess.run([str(exe)], check=True)
print('GPU stall timeout: PASS gpu-stall-timeout.txt parsed, clamped and handed to the driver before the device')
