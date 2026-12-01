# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
project(harbor_lights C)
add_executable(harbor-lights.elf harbor_lights.c)
target_compile_options(harbor-lights.elf PRIVATE -Wall -Wextra -Werror)
target_link_libraries(harbor-lights.elf PRIVATE gskit dmakit pad m)
