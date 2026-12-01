# SPDX-License-Identifier: GPL-3.0-or-later
option(NIGHTSHADE_ENABLE_AZAHAR "Include the experimental Nintendo 3DSX software core" OFF)
set(NIGHTSHADE_AZAHAR_BUILD "${PORT_ROOT}/build/retro/azahar/ps5" CACHE PATH
    "Pinned Azahar SDK build and source receipt")

if(NIGHTSHADE_ENABLE_AZAHAR)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${PORT_ROOT}/tools/build-azahar-sdk.py"
        verify "${NIGHTSHADE_AZAHAR_BUILD}"
        RESULT_VARIABLE status OUTPUT_VARIABLE identity ERROR_VARIABLE diagnostic
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT status STREQUAL "0")
        message(FATAL_ERROR "Run tools/build-azahar-sdk.py build for the optional 3DSX SDK core. ${diagnostic}")
    endif()
    set(object "${NIGHTSHADE_AZAHAR_BUILD}/azahar-native.o")
    set_source_files_properties("${object}" PROPERTIES EXTERNAL_OBJECT TRUE)
    target_sources(eden-headless PRIVATE "${object}")
    target_compile_definitions(eden-headless PRIVATE NIGHTSHADE_CORE_AZAHAR=1
        NIGHTSHADE_CORE_AZAHAR_SOFTWARE_ONLY=1
        NIGHTSHADE_CORE_AZAHAR_REVISION="${identity}")
endif()
