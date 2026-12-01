# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
include("${CMAKE_CURRENT_LIST_DIR}/ps5.cmake")
# mGBA's libretro target supplies HAVE_LOCALE/HAVE_STRTOF_L itself. The PS5
# libc implements them, but FreeBSD exposes their declarations through xlocale.
set(CMAKE_C_FLAGS_INIT "${CMAKE_C_FLAGS_INIT} -DHAVE_XLOCALE=1")
set(CMAKE_CXX_FLAGS_INIT "${CMAKE_CXX_FLAGS_INIT} -DHAVE_XLOCALE=1")
set(CMAKE_FIND_ROOT_PATH "${sdk}/target")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
