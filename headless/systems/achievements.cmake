# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later

set(NIGHTSHADE_RCHEEVOS_CHECKOUT "${PORT_ROOT}/.deps/rcheevos" CACHE PATH "Pinned local rcheevos Git checkout")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(achievement_inputs "${CMAKE_CURRENT_BINARY_DIR}/rcheevos-inputs")
execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${PORT_ROOT}/tools/prepare-classic-achievements.py"
    --checkout "${NIGHTSHADE_RCHEEVOS_CHECKOUT}" --output "${achievement_inputs}"
    RESULT_VARIABLE prepared OUTPUT_VARIABLE rc_source OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT prepared STREQUAL "0" OR NOT EXISTS "${rc_source}/src/rc_client.c")
    message(FATAL_ERROR "The pinned rcheevos source could not be prepared. See tools/prepare-classic-achievements.py.")
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${PORT_ROOT}/tools/achievement-dependency.json"
    "${PORT_ROOT}/tools/prepare-classic-achievements.py"
    "${PORT_ROOT}/tools/retro_source.py"
    "${PORT_ROOT}/tools/retro-patches/rcheevos-defined-memory-arithmetic.patch")

file(GLOB rc_runtime "${rc_source}/src/rcheevos/*.c")
add_library(nightshade-rcheevos STATIC ${rc_runtime}
    "${rc_source}/src/rc_client.c"
    "${rc_source}/src/rc_compat.c"
    "${rc_source}/src/rc_libretro.c"
    "${rc_source}/src/rc_util.c"
    "${rc_source}/src/rc_version.c"
    "${rc_source}/src/rapi/rc_api_common.c"
    "${rc_source}/src/rapi/rc_api_info.c"
    "${rc_source}/src/rapi/rc_api_runtime.c"
    "${rc_source}/src/rapi/rc_api_user.c"
    "${rc_source}/src/rhash/hash.c"
    "${rc_source}/src/rhash/hash_rom.c"
    "${rc_source}/src/rhash/md5.c")
target_compile_definitions(nightshade-rcheevos PRIVATE RC_HASH_NO_DISC RC_HASH_NO_ZIP RC_HASH_NO_ENCRYPTED)
target_include_directories(nightshade-rcheevos
    PUBLIC "${rc_source}/include" "${rc_source}/src"
    PRIVATE "${PORT_ROOT}/third_party/libretro")

target_sources(eden-headless PRIVATE "${CMAKE_CURRENT_LIST_DIR}/achievement_session.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/achievement_client.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/achievement_http.cpp")
target_compile_definitions(eden-headless PRIVATE NIGHTSHADE_ENABLE_ACHIEVEMENTS=1)
target_link_libraries(eden-headless PRIVATE nightshade-rcheevos)
