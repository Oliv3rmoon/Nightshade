# SPDX-License-Identifier: GPL-3.0-or-later
set(NIGHTSHADE_VITA3K_BUILD "${PORT_ROOT}/build/retro/vita3k/ps5" CACHE PATH
    "Pinned PS Vita interpreter SDK build and link receipt")

if(NIGHTSHADE_ENABLE_VITA3K)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(object "${NIGHTSHADE_VITA3K_BUILD}/vita3k-native.o")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${NIGHTSHADE_VITA3K_BUILD}/build-receipt.json"
        "${NIGHTSHADE_VITA3K_BUILD}/vita-link-probe.elf" "${object}")
    execute_process(COMMAND "${Python3_EXECUTABLE}"
        "${PORT_ROOT}/tools/vita-interpreter-probe/sdk/native_receipt.py" verify "${NIGHTSHADE_VITA3K_BUILD}"
        RESULT_VARIABLE status OUTPUT_VARIABLE identity ERROR_VARIABLE diagnostic
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT status STREQUAL "0")
        message(FATAL_ERROR "Provide a verified PS Vita SDK build. ${diagnostic}")
    endif()
    set_source_files_properties("${object}" PROPERTIES EXTERNAL_OBJECT TRUE)
    target_sources(eden-headless PRIVATE "${object}")
    target_compile_definitions(eden-headless PRIVATE NIGHTSHADE_CORE_VITA3K=1
        NIGHTSHADE_CORE_VITA3K_REVISION="${identity}")
endif()
