# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
project(RippleLights C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
add_executable(ripple_lights ripple_lights.c)
target_link_libraries(ripple_lights PRIVATE SceDisplay_stub SceCtrl_stub SceSysmem_stub SceProcessmgr_stub)
vita_create_self(eboot.bin ripple_lights)
vita_create_vpk(ripple-lights.vpk NSHD00034 eboot.bin NAME "Ripple Lights" VERSION "01.00")
