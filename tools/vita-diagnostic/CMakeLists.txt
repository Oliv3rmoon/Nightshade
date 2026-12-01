# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
project(RippleLights C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
add_executable(ripple_lights ripple_lights.c)
target_link_libraries(ripple_lights PRIVATE SceDisplay_stub SceCtrl_stub SceSysmem_stub SceProcessmgr_stub)
vita_create_self(eboot.bin ripple_lights)
vita_create_vpk(ripple-lights.vpk NSHD00034 eboot.bin NAME "Ripple Lights" VERSION "01.00")

add_executable(pulse_beacon pulse_beacon.c)
target_link_libraries(pulse_beacon PRIVATE SceAudio_stub SceDisplay_stub SceCtrl_stub SceSysmem_stub SceProcessmgr_stub)
vita_create_self(pulse-beacon.bin pulse_beacon)
vita_create_vpk(pulse-beacon.vpk NSHD00035 pulse-beacon.bin NAME "Pulse Beacon" VERSION "01.00")

add_executable(touch_constellation touch_constellation.c)
target_link_libraries(touch_constellation PRIVATE SceTouch_stub SceDisplay_stub SceSysmem_stub SceProcessmgr_stub)
vita_create_self(touch-constellation.bin touch_constellation)
vita_create_vpk(touch-constellation.vpk NSHD00036 touch-constellation.bin NAME "Touch Constellation" VERSION "01.00")
