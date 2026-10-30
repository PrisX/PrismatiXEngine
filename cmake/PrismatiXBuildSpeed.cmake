# Build-speed options for PrismatiXEngine: precompiled headers.
#
#   PRISMATIX_PRECOMPILED_HEADERS  AUTO (default), ON or OFF. AUTO turns them
#                                  on, except with a compiler launcher (ccache,
#                                  sccache: they cannot cache PCH compiles) and
#                                  on Emscripten, Android and iOS.
#
# Include this file, then call prismatix_resolve_pch() after project(); the
# PrismatiXEngine targets use the helpers below.

set(PRISMATIX_PRECOMPILED_HEADERS "AUTO" CACHE STRING
    "Precompiled headers: AUTO (off with a compiler launcher, Emscripten, Android, iOS), ON or OFF")
set_property(CACHE PRISMATIX_PRECOMPILED_HEADERS PROPERTY STRINGS AUTO ON OFF)

# ---------------------------------------------------------------------------
# Precompiled headers
# ---------------------------------------------------------------------------

set(PRISMATIX_PCH_DIR "${CMAKE_CURRENT_LIST_DIR}/pch")

# After project(): decide whether precompiled headers are used.
macro(prismatix_resolve_pch)
    if(PRISMATIX_PRECOMPILED_HEADERS STREQUAL "ON")
        set(PRISMATIX_USE_PCH ON)
    elseif(PRISMATIX_PRECOMPILED_HEADERS STREQUAL "OFF")
        set(PRISMATIX_USE_PCH OFF)
    elseif(PRISMATIX_PRECOMPILED_HEADERS STREQUAL "AUTO")
        set(PRISMATIX_USE_PCH ON)
        if(EMSCRIPTEN OR ANDROID OR IOS)
            set(PRISMATIX_USE_PCH OFF)
        elseif(CMAKE_CXX_COMPILER_LAUNCHER OR CMAKE_C_COMPILER_LAUNCHER)
            # ccache and sccache cannot cache a compile that uses a precompiled
            # header (sccache never, ccache only with sloppiness settings), so a
            # cached CI build is faster without them.
            set(PRISMATIX_USE_PCH OFF)
        endif()
    else()
        message(FATAL_ERROR "PRISMATIX_PRECOMPILED_HEADERS must be AUTO, ON or OFF, not '${PRISMATIX_PRECOMPILED_HEADERS}'")
    endif()
    message(STATUS "PrismatiX precompiled headers: ${PRISMATIX_USE_PCH} (${PRISMATIX_PRECOMPILED_HEADERS})")
endmacro()

# A library that only builds the precompiled header. Every target that reuses
# it must compile with the same options and no definition the host lacks, so
# there is one host per directory-wide option set (the test targets build with
# assert() enabled, the libraries without). Create a host where the options
# in effect are the ones its users get.
function(prismatix_add_pch_host host engine_root)
    if(NOT PRISMATIX_USE_PCH)
        return()
    endif()
    add_library(${host} STATIC EXCLUDE_FROM_ALL "${PRISMATIX_PCH_DIR}/PrismatiXPchAnchor.cpp")
    target_precompile_headers(${host} PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:${PRISMATIX_PCH_DIR}/PrismatiXPch.h>")
    target_include_directories(${host} PRIVATE "${engine_root}")
    target_link_libraries(${host} PRIVATE
        SDL3::SDL3 spdlog::spdlog nlohmann_json::nlohmann_json)
    prismatix_configure_target(${host})
endfunction()

# Make `target` use the host's precompiled header.
#
# The header was compiled with the definitions of the libraries it includes
# (spdlog's SPDLOG_COMPILED_LIB and SPDLOG_SHARED_LIB decide whether its
# functions are inline or imported from the DLL, so they must be the same in
# every translation unit). A user that does not link those libraries gets the
# same definitions, or MSVC warns (C4651) and the code would differ.
function(prismatix_use_pch target host)
    if(PRISMATIX_USE_PCH)
        target_compile_definitions(${target} PRIVATE
            "$<TARGET_PROPERTY:spdlog::spdlog,INTERFACE_COMPILE_DEFINITIONS>"
            "$<TARGET_PROPERTY:SDL3::SDL3,INTERFACE_COMPILE_DEFINITIONS>"
            "$<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_COMPILE_DEFINITIONS>")
        target_precompile_headers(${target} REUSE_FROM ${host})
    endif()
endfunction()
