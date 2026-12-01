# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.19)
project(NightshadeRetroMakeToolchain LANGUAGES C CXX)
# Read the selected toolchain through CMake rather than keeping a second, drifting
# copy of the native compiler flags in the upstream Make build adapter.
set(result "{}")
foreach(key IN ITEMS CMAKE_C_COMPILER CMAKE_CXX_COMPILER CMAKE_C_COMPILER_TARGET
        CMAKE_CXX_COMPILER_TARGET CMAKE_C_FLAGS CMAKE_CXX_FLAGS CMAKE_AR CMAKE_SYSROOT)
    set(value "${${key}}")
    string(REPLACE "\\" "\\\\" value "${value}")
    string(REPLACE "\"" "\\\"" value "${value}")
    string(JSON result SET "${result}" "${key}" "\"${value}\"")
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/compiler.json" "${result}\n")
