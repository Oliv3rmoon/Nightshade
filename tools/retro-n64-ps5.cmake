# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
include("${CMAKE_CURRENT_LIST_DIR}/retro-ps5.cmake")
# GLideN64 uses the same OpenGL declarations as Nightshade's renderer. These
# must come from the native dependency bundle, never the build host's headers.
set(n64_native_deps "$ENV{EDEN_NATIVE_C_DEPS}")
if(NOT EXISTS "${n64_native_deps}/include/GL/gl.h")
    message(FATAL_ERROR "Set EDEN_NATIVE_C_DEPS to the native dependency bundle containing include/GL/gl.h")
endif()
set(CMAKE_C_FLAGS_INIT "${CMAKE_C_FLAGS_INIT} -isystem ${n64_native_deps}/include -DNIGHTSHADE_PS5=1")
set(CMAKE_CXX_FLAGS_INIT "${CMAKE_CXX_FLAGS_INIT} -isystem ${n64_native_deps}/include -DNIGHTSHADE_PS5=1")
