# Build-speed options for PrismatiXEngine: a fast linker, precompiled headers
# and unity batches. None changes what the code does; each can be switched
# off, and a shipping build (.github/workflows/release.yml) turns the linker
# and unity options off so its binaries are compiled and linked file by file
# with the toolchain's own linker.
#
#   PRISMATIX_FAST_LINK            ON (default) uses lld-link on Windows (CMake
#                                  3.29+), mold or lld on Linux and falls back
#                                  to /DEBUG:FASTLINK for Debug and
#                                  RelWithDebInfo with MSVC's link.exe, each
#                                  only when it is found and works.
#   PRISMATIX_PRECOMPILED_HEADERS  AUTO (default), ON or OFF. AUTO turns them
#                                  on, except with a compiler launcher (ccache,
#                                  sccache: they cannot cache PCH compiles) and
#                                  on Emscripten, Android and iOS.
#   PRISMATIX_UNITY_BUILD          AUTO (default), ON or OFF. Compiles the
#                                  runtime libraries' sources in batches of
#                                  PRISMATIX_UNITY_BATCH_SIZE (one translation
#                                  unit includes several .cpp files), which
#                                  parses each shared header once per batch.
#                                  AUTO turns it on for MSVC; the other
#                                  toolchains compile file by file unless ON
#                                  is passed.
#
# Unity batches need every .cpp file of a library to compile in one
# translation unit with its neighbours: no two files may define the same
# name at namespace scope (anonymous namespaces included), a file-local
# helper must not take the name of a function another file calls, and a
# file's macros must not leak into the next (a file that includes
# <windows.h> defines NOMINMAX and WIN32_LEAN_AND_MEAN first). Helpers that
# several files share live in a header beside them (Engine/SDK/ResourceRules.h,
# the *Internal.h headers). The Windows CI job compiles the batches, so a
# collision fails there; a source that cannot share a batch is marked
# SKIP_UNITY_BUILD_INCLUSION in PrismatiXEngine/CMakeLists.txt.
#
# Include this file before project(), call prismatix_detect_fast_linker() there,
# then prismatix_apply_fast_linker() and prismatix_resolve_pch() right after
# project(); PrismatiXEngine uses the PCH helpers below.

option(PRISMATIX_FAST_LINK "Link with lld-link (Windows), mold or lld (Linux) when available" ON)
set(PRISMATIX_PRECOMPILED_HEADERS "AUTO" CACHE STRING
    "Precompiled headers: AUTO (off with a compiler launcher, Emscripten, Android, iOS), ON or OFF")
set_property(CACHE PRISMATIX_PRECOMPILED_HEADERS PROPERTY STRINGS AUTO ON OFF)
set(PRISMATIX_UNITY_BUILD "AUTO" CACHE STRING
    "Unity batches for the runtime libraries: AUTO (on with MSVC), ON or OFF")
set_property(CACHE PRISMATIX_UNITY_BUILD PROPERTY STRINGS AUTO ON OFF)
set(PRISMATIX_UNITY_BATCH_SIZE "8" CACHE STRING
    "Most .cpp files in one unity batch (PRISMATIX_UNITY_BUILD)")

# ---------------------------------------------------------------------------
# Linker
# ---------------------------------------------------------------------------

# Before project(): find lld-link so CMake's own linker selection can use it.
macro(prismatix_detect_fast_linker)
    if(PRISMATIX_FAST_LINK AND CMAKE_HOST_WIN32 AND
       CMAKE_VERSION VERSION_GREATER_EQUAL 3.29 AND CMAKE_GENERATOR MATCHES "^Ninja")
        find_program(PRISMATIX_LLD_LINK NAMES lld-link
            HINTS
                "$ENV{VCINSTALLDIR}/Tools/Llvm/x64/bin"
                "$ENV{VCToolsInstallDir}/../Llvm/x64/bin"
                "$ENV{ProgramFiles}/LLVM/bin"
            DOC "lld-link, used when PRISMATIX_FAST_LINK is ON")
        if(PRISMATIX_LLD_LINK AND NOT CMAKE_LINKER_LLD)
            set(CMAKE_LINKER_LLD "${PRISMATIX_LLD_LINK}" CACHE FILEPATH
                "Path of lld-link (CMake's LLD linker type)")
        endif()
    endif()
endmacro()

# After project(): select the linker. Only the linker and its debug-info
# format change; objects and libraries are the same.
macro(prismatix_apply_fast_linker)
    set(PRISMATIX_FAST_LINKER "")
    if(NOT PRISMATIX_FAST_LINK OR EMSCRIPTEN OR ANDROID OR IOS OR APPLE)
        # Off, or a toolchain with its own fast linker (Apple's ld, wasm-ld, the NDK's lld).
    elseif(MSVC)
        if(PRISMATIX_LLD_LINK AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.29 AND
           CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
            set(CMAKE_LINKER_TYPE LLD)
            set(PRISMATIX_FAST_LINKER "lld-link (${PRISMATIX_LLD_LINK})")
        else()
            # link.exe: share the type information in the PDB instead of
            # copying it from every object (Debug and RelWithDebInfo only, so
            # a Release binary's debug info is untouched).
            add_link_options(
                "$<$<AND:$<CONFIG:Debug,RelWithDebInfo>,$<LINK_LANGUAGE:C,CXX>>:LINKER:/DEBUG:FASTLINK>")
            set(PRISMATIX_FAST_LINKER "link.exe /DEBUG:FASTLINK (Debug, RelWithDebInfo)")
        endif()
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        include(CheckLinkerFlag)
        find_program(PRISMATIX_MOLD_LINKER NAMES mold)
        find_program(PRISMATIX_LLD_LINKER NAMES ld.lld lld)
        foreach(_prismatix_linker IN ITEMS mold lld)
            string(TOUPPER "${_prismatix_linker}" _prismatix_linker_var)
            if(NOT PRISMATIX_FAST_LINKER AND PRISMATIX_${_prismatix_linker_var}_LINKER)
                # Link a trial program: the linker must exist and the compiler
                # driver must accept -fuse-ld=<linker> (GCC before 12 has no mold).
                check_linker_flag(CXX "-fuse-ld=${_prismatix_linker}"
                    PRISMATIX_LINKER_WORKS_${_prismatix_linker_var})
                if(PRISMATIX_LINKER_WORKS_${_prismatix_linker_var})
                    add_link_options("-fuse-ld=${_prismatix_linker}")
                    set(PRISMATIX_FAST_LINKER "${_prismatix_linker}")
                endif()
            endif()
        endforeach()
    endif()
    if(PRISMATIX_FAST_LINK)
        if(PRISMATIX_FAST_LINKER)
            message(STATUS "PrismatiX fast linker: ${PRISMATIX_FAST_LINKER}")
        else()
            message(STATUS "PrismatiX fast linker: none (the toolchain's default linker)")
        endif()
    endif()
endmacro()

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

# ---------------------------------------------------------------------------
# Unity batches
# ---------------------------------------------------------------------------

# After project(): decide whether the runtime libraries compile in batches.
macro(prismatix_resolve_unity_build)
    if(PRISMATIX_UNITY_BUILD STREQUAL "ON")
        set(PRISMATIX_USE_UNITY ON)
    elseif(PRISMATIX_UNITY_BUILD STREQUAL "OFF")
        set(PRISMATIX_USE_UNITY OFF)
    elseif(PRISMATIX_UNITY_BUILD STREQUAL "AUTO")
        # Verified with MSVC, the compiler of the Windows CI job that builds
        # them (a compiler cache stores a batch as one entry, which costs an
        # edited file's batch-mates a miss, not the whole build).
        if(MSVC)
            set(PRISMATIX_USE_UNITY ON)
        else()
            set(PRISMATIX_USE_UNITY OFF)
        endif()
    else()
        message(FATAL_ERROR "PRISMATIX_UNITY_BUILD must be AUTO, ON or OFF, not '${PRISMATIX_UNITY_BUILD}'")
    endif()
    if(NOT PRISMATIX_UNITY_BATCH_SIZE MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "PRISMATIX_UNITY_BATCH_SIZE must be a positive number, not '${PRISMATIX_UNITY_BATCH_SIZE}'")
    endif()
    if(PRISMATIX_USE_UNITY)
        message(STATUS "PrismatiX unity build: ON, ${PRISMATIX_UNITY_BATCH_SIZE} files a batch (${PRISMATIX_UNITY_BUILD})")
    else()
        message(STATUS "PrismatiX unity build: OFF (${PRISMATIX_UNITY_BUILD})")
    endif()
endmacro()

# Compile `target`'s C++ sources in unity batches when they are on. A source
# with its own compile definitions or options stays out of the batches (CMake
# does that), and so does any source marked SKIP_UNITY_BUILD_INCLUSION.
function(prismatix_unity_build target)
    if(PRISMATIX_USE_UNITY)
        set_target_properties(${target} PROPERTIES
            UNITY_BUILD ON
            UNITY_BUILD_MODE BATCH
            UNITY_BUILD_BATCH_SIZE ${PRISMATIX_UNITY_BATCH_SIZE})
        if(MSVC)
            # A batch is several translation units in one object. With debug
            # info embedded in the object (/Z7, the CI compiler cache) a batch
            # of the runtime core passes COFF's 65,279-section limit (C1128).
            target_compile_options(${target} PRIVATE /bigobj)
        endif()
    endif()
endfunction()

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
