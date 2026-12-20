cmake_minimum_required(VERSION 3.21)

include(GNUInstallDirs)
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/PrismatiXContractVersions.cmake")

set(PRISMATIX_GENERATED_INCLUDE_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${PRISMATIX_GENERATED_INCLUDE_DIR}/Engine/SDK")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine/SDK/ContractVersions.h.in"
    "${PRISMATIX_GENERATED_INCLUDE_DIR}/Engine/SDK/ContractVersions.h"
    @ONLY
)

execute_process(
    COMMAND git -c safe.directory=${CMAKE_SOURCE_DIR} rev-parse HEAD
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE PRISMATIX_ENGINE_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
string(LENGTH "${PRISMATIX_ENGINE_COMMIT}" PRISMATIX_ENGINE_COMMIT_LENGTH)
if(NOT PRISMATIX_ENGINE_COMMIT_LENGTH EQUAL 40 OR
   NOT PRISMATIX_ENGINE_COMMIT MATCHES "^[0-9a-fA-F]+$")
    set(PRISMATIX_ENGINE_COMMIT "0000000000000000000000000000000000000000")
endif()
if(NOT DEFINED PRISMATIX_TARGET_TRIPLE OR PRISMATIX_TARGET_TRIPLE STREQUAL "")
    if(ANDROID AND CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
        set(PRISMATIX_TARGET_TRIPLE "aarch64-linux-android")
    elseif(ANDROID)
        set(PRISMATIX_TARGET_TRIPLE "${CMAKE_ANDROID_ARCH_ABI}-linux-android")
    elseif(MSVC AND MSVC_CXX_ARCHITECTURE_ID STREQUAL "ARM64")
        set(PRISMATIX_TARGET_TRIPLE "aarch64-pc-windows-msvc")
    elseif(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(PRISMATIX_TARGET_TRIPLE "x86_64-pc-windows-msvc")
    elseif(IOS AND CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
        set(PRISMATIX_TARGET_TRIPLE "arm64-apple-ios-simulator")
    elseif(IOS)
        set(PRISMATIX_TARGET_TRIPLE "arm64-apple-ios")
    elseif(APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$")
        set(PRISMATIX_TARGET_TRIPLE "aarch64-apple-darwin")
    elseif(APPLE)
        set(PRISMATIX_TARGET_TRIPLE "x86_64-apple-darwin")
    elseif(UNIX AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$")
        set(PRISMATIX_TARGET_TRIPLE "aarch64-unknown-linux-gnu")
    else()
        set(PRISMATIX_TARGET_TRIPLE "x86_64-unknown-linux-gnu")
    endif()
endif()
# The build tree carries its own manifest, so `--runtime out/build/<preset>/
# PrismatiXEngine` works without an install; the installed one points from
# share/PrismatiX to bin.
set(PRISMATIX_RUNTIME_BIN_DIR ".")
# The compiled-story format this Player and Packager read (Runtime IR and
# source map, ContractBinary.h): the CLI refuses a runtime of another
# format with one sentence instead of the Packager's PXPKG1223/PXPKG1239.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/SDK/ContractBinary.h" PRISMATIX_CONTENT_FORMAT_LINE
     REGEX "kFormatRevision = [0-9]+")
string(REGEX MATCH "kFormatRevision = ([0-9]+)" PRISMATIX_CONTENT_FORMAT_MATCH "${PRISMATIX_CONTENT_FORMAT_LINE}")
set(PRISMATIX_CONTENT_FORMAT "${CMAKE_MATCH_1}")
if(NOT PRISMATIX_CONTENT_FORMAT MATCHES "^[0-9]+$")
    message(FATAL_ERROR "Could not read kFormatRevision from Engine/SDK/ContractBinary.h")
endif()
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/PrismatiXRuntimeManifest.json.in"
    "${CMAKE_CURRENT_BINARY_DIR}/runtime-manifest.json"
    @ONLY
)
set(PRISMATIX_RUNTIME_BIN_DIR "../../bin")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/PrismatiXRuntimeManifest.json.in"
    "${CMAKE_CURRENT_BINARY_DIR}/install/runtime-manifest.json"
    @ONLY
)
# release-inventory.json names the commit the binaries were built from:
# written at build time (cmake/PrismatiXReleaseInventory.cmake), every build.
add_custom_target(PrismatiXReleaseInventory ALL
    COMMAND ${CMAKE_COMMAND} "-DPX_SOURCE_DIR=${CMAKE_SOURCE_DIR}"
        "-DPX_TEMPLATE=${CMAKE_CURRENT_SOURCE_DIR}/PrismatiXReleaseInventory.json.in"
        "-DPX_OUTPUT=${CMAKE_CURRENT_BINARY_DIR}/release-inventory.json"
        "-DPRISMATIX_ENGINE_VERSION=${PRISMATIX_ENGINE_VERSION}" "-DPRISMATIX_TARGET_TRIPLE=${PRISMATIX_TARGET_TRIPLE}"
        -P "${CMAKE_SOURCE_DIR}/cmake/PrismatiXReleaseInventory.cmake"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/release-inventory.json"
    COMMENT "Recording the engine commit in release-inventory.json"
    VERBATIM)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/PreviewContractManifest.json.in"
    "${CMAKE_CURRENT_BINARY_DIR}/preview-contract.json"
    @ONLY
)

# One precompiled header (cmake/pch/PrismatiXPch.h) serves every library and
# application below; the test targets get their own host further down, where
# assert() is enabled. See cmake/PrismatiXBuildSpeed.cmake.
prismatix_add_pch_host(PrismatiXPch "${CMAKE_CURRENT_SOURCE_DIR}")

add_library(PrismatiXRuntimeContracts STATIC
    Engine/Core/SemanticVersion.cpp
    Engine/SDK/CharacterResources.cpp
    Engine/SDK/FontIntegrity.cpp
    Engine/SDK/GameCatalogResources.cpp
    Engine/SDK/Motion.cpp
    Engine/SDK/Portrait.cpp
    Engine/SDK/PackageManifest.cpp
    Engine/SDK/RuntimeIr.cpp
    Engine/SDK/RuntimeLibraries.cpp
    Engine/SDK/SourceMap.cpp
    Engine/SDK/Ui.cpp
    Engine/SDK/UiComponent.cpp
    Engine/SDK/UiJson.cpp
    Engine/SDK/UiParseAnimation.cpp
    Engine/SDK/UiParseBehavior.cpp
    Engine/SDK/UiParseCommon.cpp
)
add_library(PrismatiX::RuntimeContracts ALIAS PrismatiXRuntimeContracts)
set_target_properties(PrismatiXRuntimeContracts PROPERTIES
    EXPORT_NAME RuntimeContracts)
prismatix_configure_target(PrismatiXRuntimeContracts)
prismatix_use_pch(PrismatiXRuntimeContracts PrismatiXPch)
prismatix_unity_build(PrismatiXRuntimeContracts)
target_include_directories(PrismatiXRuntimeContracts PUBLIC
    $<BUILD_INTERFACE:${PRISMATIX_GENERATED_INCLUDE_DIR}>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/PrismatiX>
)
target_link_libraries(PrismatiXRuntimeContracts PUBLIC
    nlohmann_json::nlohmann_json
)

# Whether the shadercross the build runs (and the Packager links) has the
# DirectX Shader Compiler. Microsoft publishes it for Windows and x64 Linux
# only; SDL_shadercross's package config records it (SDLSHADERCROSS_DXC,
# vcpkg/overlay-ports/sdl3-shadercross). Without it the built-in shaders
# carry no DXIL (only Windows Players use it), and the Packager makes DXIL
# for Windows distributions with an external dxc (PRISMATIX_DXC).
if(DEFINED SDLSHADERCROSS_DXC)
    set(PRISMATIX_SHADERCROSS_DXIL ${SDLSHADERCROSS_DXC})
elseif(CMAKE_HOST_APPLE OR (CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND
       CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$"))
    set(PRISMATIX_SHADERCROSS_DXIL OFF)
else()
    set(PRISMATIX_SHADERCROSS_DXIL ON)
endif()

if(NOT EMSCRIPTEN)
add_library(PrismatiXSDK STATIC
    Engine/SDK/Packager.cpp
    Engine/SDK/PackagerArchive.cpp
    Engine/SDK/PackagerCommon.cpp
    Engine/SDK/PackagerEffects.cpp
    Engine/SDK/PackagerHints.cpp
    Engine/SDK/PackagerNoticeAudit.cpp
    Engine/SDK/PackagerNotices.cpp
    Engine/SDK/PackagerRequest.cpp
    Engine/SDK/PackagerValidation.cpp
    Engine/SDK/PackageBranding.cpp
    Engine/SDK/PackageBrandingLayout.cpp
    Engine/SDK/PackageBrandingPe.cpp
    Engine/SDK/UiTypeRegistry.cpp
)
add_library(PrismatiX::SDK ALIAS PrismatiXSDK)
set_target_properties(PrismatiXSDK PROPERTIES EXPORT_NAME SDK)
prismatix_configure_target(PrismatiXSDK)
prismatix_use_pch(PrismatiXSDK PrismatiXPch)
prismatix_unity_build(PrismatiXSDK)
target_include_directories(PrismatiXSDK PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/PrismatiX>
)
target_link_libraries(PrismatiXSDK PUBLIC
    PrismatiXRuntimeContracts
    zstd::libzstd
    SDL3::SDL3
    SDL3_ttf::SDL3_ttf
)
if(ANDROID OR IOS)
    # Packaging (and so custom-effect shader compilation) runs on the host.
    # The Android and iOS Players link PrismatiXSDK only for package verification.
    target_compile_definitions(PrismatiXSDK PRIVATE
        PRISMATIX_OFFLINE_SHADER_COMPILER=0)
else()
    target_link_libraries(PrismatiXSDK PUBLIC
        SDL3_shadercross::SDL3_shadercross)
    target_compile_definitions(PrismatiXSDK PRIVATE
        PRISMATIX_OFFLINE_SHADER_COMPILER=1)
    # Public so the packaging tests expect the same shader formats.
    if(PRISMATIX_SHADERCROSS_DXIL)
        target_compile_definitions(PrismatiXSDK PUBLIC PRISMATIX_PACKAGER_LINKED_DXC=1)
    else()
        target_compile_definitions(PrismatiXSDK PUBLIC PRISMATIX_PACKAGER_LINKED_DXC=0)
    endif()
endif()
if(TARGET MbedTLS::mbedcrypto)
    target_link_libraries(PrismatiXSDK PUBLIC MbedTLS::mbedcrypto)
elseif(TARGET MbedTLS::tfpsacrypto)
    target_link_libraries(PrismatiXSDK PUBLIC MbedTLS::tfpsacrypto)
elseif(TARGET MbedTLS::mbedtls)
    target_link_libraries(PrismatiXSDK PUBLIC MbedTLS::mbedtls)
endif()

add_library(PrismatiXPackagerSDK INTERFACE)
add_library(PrismatiX::PackagerSDK ALIAS PrismatiXPackagerSDK)
target_link_libraries(PrismatiXPackagerSDK INTERFACE PrismatiXSDK)
if(NOT ANDROID AND NOT IOS)
    target_link_libraries(PrismatiXPackagerSDK INTERFACE
        SDL3_shadercross::SDL3_shadercross)
endif()

endif()


file(GLOB_RECURSE PRISMATIX_RUNTIME_CORE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine/*.cpp"
)

if(NOT EMSCRIPTEN)
    find_program(PRISMATIX_SHADERCROSS_EXECUTABLE
        NAMES shadercross
        REQUIRED
    )
    set(PRISMATIX_BUILTIN_SHADER_DIR
        "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders")
    # Offline-compiles one built-in fragment shader and embeds every
    # artifact as SelectBuiltIn<name>Shader().
    function(prismatix_builtin_shader name stem)
        set(source "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Builtin/${stem}.frag.hlsl")
        set(spirv "${PRISMATIX_BUILTIN_SHADER_DIR}/${stem}.frag.spv")
        set(dxil "${PRISMATIX_BUILTIN_SHADER_DIR}/${stem}.frag.dxil")
        set(msl "${PRISMATIX_BUILTIN_SHADER_DIR}/${stem}.frag.msl")
        set(generated "${PRISMATIX_BUILTIN_SHADER_DIR}/BuiltIn${name}Shaders.generated.cpp")
        if(APPLE OR NOT PRISMATIX_SHADERCROSS_DXIL)
            add_custom_command(
                OUTPUT "${spirv}" "${msl}"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${PRISMATIX_BUILTIN_SHADER_DIR}"
                COMMAND "${PRISMATIX_SHADERCROSS_EXECUTABLE}" "${source}"
                        --source HLSL --dest SPIRV --stage fragment
                        --entrypoint main --output "${spirv}"
                COMMAND "${PRISMATIX_SHADERCROSS_EXECUTABLE}" "${spirv}"
                        --source SPIRV --dest MSL --stage fragment
                        --entrypoint main --output "${msl}"
                DEPENDS "${source}"
                COMMENT "Offline-compiling PrismatiX built-in ${stem} shader"
                VERBATIM)
            set(inputs -DINPUT_SPIRV=${spirv} -DINPUT_MSL=${msl})
            set(artifacts "${spirv}" "${msl}")
        else()
            add_custom_command(
                OUTPUT "${spirv}" "${dxil}" "${msl}"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${PRISMATIX_BUILTIN_SHADER_DIR}"
                COMMAND "${PRISMATIX_SHADERCROSS_EXECUTABLE}" "${source}"
                        --source HLSL --dest SPIRV --stage fragment
                        --entrypoint main --output "${spirv}"
                COMMAND "${PRISMATIX_SHADERCROSS_EXECUTABLE}" "${source}"
                        --source HLSL --dest DXIL --stage fragment
                        --entrypoint main --output "${dxil}"
                COMMAND "${PRISMATIX_SHADERCROSS_EXECUTABLE}" "${source}"
                        --source HLSL --dest MSL --stage fragment
                        --entrypoint main --output "${msl}"
                DEPENDS "${source}"
                COMMENT "Offline-compiling PrismatiX built-in ${stem} shader"
                VERBATIM)
            set(inputs -DINPUT_SPIRV=${spirv} -DINPUT_DXIL=${dxil} -DINPUT_MSL=${msl})
            set(artifacts "${spirv}" "${dxil}" "${msl}")
        endif()
        add_custom_command(
            OUTPUT "${generated}"
            COMMAND "${CMAKE_COMMAND}" -DNAME=${name} ${inputs}
                    -DOUTPUT=${generated}
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/GenerateBuiltInShaders.cmake"
            DEPENDS ${artifacts}
                "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/GenerateBuiltInShaders.cmake"
            COMMENT "Embedding offline-compiled PrismatiX ${stem} shaders"
            VERBATIM)
        set_source_files_properties("${generated}" PROPERTIES GENERATED TRUE)
        set(PRISMATIX_RUNTIME_CORE_SOURCES ${PRISMATIX_RUNTIME_CORE_SOURCES}
            "${generated}" PARENT_SCOPE)
    endfunction()
    prismatix_builtin_shader(Compositor compositor)
endif()
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/SDK/")
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/Core/SemanticVersion\.cpp$")
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/Runtime\\.cpp$")
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/Platform/")
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/Accessibility/SpeechService\\.cpp$")
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/Accessibility/PlatformSemanticAdapter\\.cpp$")
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/Accessibility/PlatformSemanticAdapterMac\\.mm$")
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/Accessibility/PlatformSemanticAdapterLinux\\.cpp$")
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/Video/VideoPlayer\\.cpp$")
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/IO/")
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/Progression/(GameSettings|GlobalProfileStore|Persist|SaveSystem|SaveStageJson|SaveAudioJson|SnapshotSections|RollbackHistory)\\.cpp$")
list(FILTER PRISMATIX_RUNTIME_CORE_SOURCES EXCLUDE REGEX "/Engine/UI/UITypeManifest\\.cpp$")

# The rule images every Player carries for Story wipes (Resources/Rules,
# drawn by scripts/generate-rule-images.mjs, CC0), embedded as bytes.
set(PRISMATIX_BUILTIN_RULES horizontal vertical diagonal iris blinds checker noise)
set(PRISMATIX_BUILTIN_RULES_CPP "${CMAKE_CURRENT_BINARY_DIR}/generated/BuiltinRules.generated.cpp")
set(_prismatix_rules "// Generated by PrismatiXEngine/CMakeLists.txt from Resources/Rules.\n")
string(APPEND _prismatix_rules "#include <cstddef>\n#include <cstdint>\n#include <span>\n#include <string_view>\n\n")
string(APPEND _prismatix_rules "namespace px::graphics::builtin_rules {\n")
foreach(_prismatix_rule IN LISTS PRISMATIX_BUILTIN_RULES)
    set(_prismatix_rule_file "${PROJECT_SOURCE_DIR}/Resources/Rules/${_prismatix_rule}.png")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_prismatix_rule_file}")
    file(READ "${_prismatix_rule_file}" _prismatix_rule_hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _prismatix_rule_hex "${_prismatix_rule_hex}")
    string(APPEND _prismatix_rules "static const std::uint8_t k_${_prismatix_rule}[] = {${_prismatix_rule_hex}};\n")
endforeach()
string(APPEND _prismatix_rules "struct Rule { std::string_view name; std::span<const std::uint8_t> png; };\n")
string(APPEND _prismatix_rules "extern const Rule kRules[] = {\n")
foreach(_prismatix_rule IN LISTS PRISMATIX_BUILTIN_RULES)
    string(APPEND _prismatix_rules "    {\"${_prismatix_rule}\", k_${_prismatix_rule}},\n")
endforeach()
list(LENGTH PRISMATIX_BUILTIN_RULES _prismatix_rule_count)
string(APPEND _prismatix_rules "};\nextern const std::size_t kRuleCount = ${_prismatix_rule_count};\n}  // namespace px::graphics::builtin_rules\n")
file(CONFIGURE OUTPUT "${PRISMATIX_BUILTIN_RULES_CPP}" CONTENT "${_prismatix_rules}" @ONLY)
list(APPEND PRISMATIX_RUNTIME_CORE_SOURCES "${PRISMATIX_BUILTIN_RULES_CPP}")

add_library(PrismatiXRuntimeCore STATIC ${PRISMATIX_RUNTIME_CORE_SOURCES})
add_library(PrismatiX::RuntimeCore ALIAS PrismatiXRuntimeCore)
prismatix_configure_target(PrismatiXRuntimeCore)
prismatix_use_pch(PrismatiXRuntimeCore PrismatiXPch)
prismatix_unity_build(PrismatiXRuntimeCore)
# Engine/Native/PxPluginAbi.h, the native extensions' C ABI, defines PX_LOG_*
# constants under the names of Engine/Support/Logger.h's logging macros.
set_source_files_properties(Engine/Native/NativePluginHost.cpp PROPERTIES
    SKIP_UNITY_BUILD_INCLUSION ON)

target_include_directories(PrismatiXRuntimeCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)
target_link_libraries(PrismatiXRuntimeCore PUBLIC
    SDL3::SDL3
    SDL3_image::SDL3_image
    SDL3_ttf::SDL3_ttf
    SDL3_mixer::SDL3_mixer
    spdlog::spdlog
    nlohmann_json::nlohmann_json
    PrismatiXRuntimeContracts
)
target_link_libraries(PrismatiXRuntimeCore PRIVATE qjs)
# Native extension libraries (Engine/Native) load with dlopen outside Windows.
if(NOT EMSCRIPTEN AND CMAKE_DL_LIBS)
    target_link_libraries(PrismatiXRuntimeCore PUBLIC ${CMAKE_DL_LIBS})
endif()
if(EMSCRIPTEN)
    target_link_libraries(PrismatiXRuntimeCore PRIVATE
        utf8proc::utf8proc
        libunibreak::libunibreak
        prismatix_fribidi_wasm
    )
    add_dependencies(PrismatiXRuntimeCore prismatix_fribidi_external)
else()
    target_link_libraries(PrismatiXRuntimeCore PRIVATE
        utf8proc::utf8proc
        libunibreak::libunibreak
        PkgConfig::FRIBIDI
    )
endif()
target_compile_definitions(PrismatiXRuntimeCore PRIVATE
    PRISMATIX_UNICODE_TEXT_LIBS=1)

if(NOT EMSCRIPTEN)
    file(GLOB_RECURSE PRISMATIX_NATIVE_PLATFORM_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Engine/IO/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Platform/*.cpp"
    )
    list(APPEND PRISMATIX_NATIVE_PLATFORM_SOURCES
        Engine/Runtime.cpp
        Engine/Accessibility/SpeechService.cpp
        Engine/Accessibility/PlatformSemanticAdapter.cpp
        Engine/Video/VideoPlayer.cpp
        Engine/UI/UITypeManifest.cpp
        Engine/Progression/GameSettings.cpp
        Engine/Progression/GlobalProfileStore.cpp
        Engine/Progression/Persist.cpp
        Engine/Progression/SaveSystem.cpp
        Engine/Progression/SaveStageJson.cpp
        Engine/Progression/SaveAudioJson.cpp
        Engine/Progression/SnapshotSections.cpp
        Engine/Progression/RollbackHistory.cpp
    )
    # ctx.net.fetch through NSURLSession on macOS and iOS.
    if(APPLE)
        list(APPEND PRISMATIX_NATIVE_PLATFORM_SOURCES
            Engine/Platform/HttpClientApple.mm)
        set_source_files_properties(Engine/Platform/HttpClientApple.mm PROPERTIES
            COMPILE_FLAGS "-fobjc-arc" SKIP_PRECOMPILE_HEADERS ON SKIP_UNITY_BUILD_INCLUSION ON)
    endif()
    if(APPLE AND NOT IOS)
        list(APPEND PRISMATIX_NATIVE_PLATFORM_SOURCES
            Engine/Accessibility/PlatformSemanticAdapterMac.mm)
    elseif(UNIX AND NOT ANDROID)
        list(APPEND PRISMATIX_NATIVE_PLATFORM_SOURCES
            Engine/Accessibility/PlatformSemanticAdapterLinux.cpp)
    endif()
    add_library(PrismatiXRuntimePlatformNative STATIC
        ${PRISMATIX_NATIVE_PLATFORM_SOURCES})
    add_library(PrismatiX::RuntimePlatformNative ALIAS
        PrismatiXRuntimePlatformNative)
    prismatix_configure_target(PrismatiXRuntimePlatformNative)
    # On Apple systems this library also compiles Objective-C++ (the
    # accessibility adapter, NSURLSession), and the shared precompiled header
    # is C++ only: CMake cannot reuse it for an Objective-C++ target ("Unable
    # to resolve full path of PCH-header ... cmake_pch.objcxx.hxx"), so there
    # it builds without one.
    if(NOT APPLE)
        prismatix_use_pch(PrismatiXRuntimePlatformNative PrismatiXPch)
    endif()
    prismatix_unity_build(PrismatiXRuntimePlatformNative)
    target_include_directories(PrismatiXRuntimePlatformNative PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/Engine
    )
    target_include_directories(PrismatiXRuntimePlatformNative PRIVATE
        ${FFMPEG_INCLUDE_DIRS}
    )
    target_link_libraries(PrismatiXRuntimePlatformNative PUBLIC
        PrismatiXRuntimeCore
        PrismatiXSDK
        prismatix_mbedcrypto
        zstd::libzstd
        ${FFMPEG_LIBRARIES}
    )
    if(WIN32)
        target_link_libraries(PrismatiXRuntimePlatformNative PUBLIC
            uiautomationcore oleaut32 ole32 winhttp)
    elseif(IOS)
        target_link_libraries(PrismatiXRuntimePlatformNative PUBLIC
            "-framework UIKit" "-framework Foundation")
    elseif(APPLE)
        target_link_libraries(PrismatiXRuntimePlatformNative PUBLIC
            "-framework AppKit" "-framework Foundation")
        set_source_files_properties(
            Engine/Accessibility/PlatformSemanticAdapterMac.mm
            PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    elseif(ANDROID)
        # SDL3's static CMake config also exports these; listed so a
        # static link cannot miss them.
        target_link_libraries(PrismatiXRuntimePlatformNative PUBLIC
            android log)
    elseif(UNIX)
        target_link_libraries(PrismatiXRuntimePlatformNative PUBLIC
            PkgConfig::DBUS)
    endif()

    add_library(PrismatiXRuntime INTERFACE)
    target_link_libraries(PrismatiXRuntime INTERFACE
        PrismatiXRuntimePlatformNative)
endif()

if(ANDROID)
    # FFmpeg and FriBidi are LGPL and must ship as replaceable shared
    # libraries (vcpkg/triplets/arm64-android-prismatix.cmake).
    set(PRISMATIX_ANDROID_SHARED_LIBRARIES)
    foreach(_library IN LISTS FFMPEG_LIBRARIES FRIBIDI_LINK_LIBRARIES)
        if(_library MATCHES "\\.so$" AND EXISTS "${_library}")
            list(APPEND PRISMATIX_ANDROID_SHARED_LIBRARIES "${_library}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES PRISMATIX_ANDROID_SHARED_LIBRARIES)
    if(NOT PRISMATIX_ANDROID_SHARED_LIBRARIES)
        message(FATAL_ERROR "The Android Player needs FFmpeg as shared libraries "
            "(vcpkg/triplets/arm64-android-prismatix.cmake); found: ${FFMPEG_LIBRARIES}")
    endif()
    # SDLActivity refuses to start when its Java glue and the native SDL
    # differ, so catch a mismatch with the template's copy at configure time.
    set(_sdl_activity "${CMAKE_SOURCE_DIR}/packages/cli/templates/android/app/src/main/java/org/libsdl/app/SDLActivity.java")
    file(STRINGS "${_sdl_activity}" _sdl_java_versions
        REGEX "SDL_(MAJOR|MINOR|MICRO)_VERSION = [0-9]+;")
    set(_sdl_java_version)
    foreach(_part IN ITEMS MAJOR MINOR MICRO)
        string(REGEX MATCH "SDL_${_part}_VERSION = ([0-9]+)" _match "${_sdl_java_versions}")
        list(APPEND _sdl_java_version "${CMAKE_MATCH_1}")
    endforeach()
    list(JOIN _sdl_java_version "." _sdl_java_version)
    if(NOT _sdl_java_version STREQUAL SDL3_VERSION)
        message(FATAL_ERROR "Native SDL is ${SDL3_VERSION} but the Android template's "
            "Java glue is ${_sdl_java_version}. Copy android-project/app/src/main/java/org/ "
            "from the SDL ${SDL3_VERSION} source release into "
            "packages/cli/templates/android/app/src/main/java/.")
    endif()
endif()

if(NOT EMSCRIPTEN)
# PrismatiXPlayer is the shipped Player. PrismatiXPlayerQA is the same Player
# with the QA IPC test interface (Applications/Player/QaIpc.h, driven by
# `prismatix test`) compiled in; tests and QA packs use it, games never ship it.
#
# Both Players are the same program except for the translation units that read
# PRISMATIX_QA_HOOKS. Those few (PlayerBoot, PlayerInit, PlayerMainLoop and
# QaIpc) are compiled once per Player; every other Player source is compiled
# once, into the PrismatiXPlayerCommon object library, and linked into both.
# Common sources must not read PRISMATIX_QA_HOOKS (checked below at configure
# time), so compiling them without the definition is the same code for both.
set(PRISMATIX_PLAYER_COMMON_SOURCES
    Applications/PlayerMain.cpp
    Applications/Player/PlayerLocale.cpp
    Applications/Player/PlayerSaves.cpp
    Applications/Player/PlayerBuiltinText.cpp
    Applications/Player/PlayerStartup.cpp
    Applications/Player/PlayerScreens.cpp
    Applications/Player/PlayerViewModels.cpp
    Applications/Player/PlayerOptions.cpp
    Applications/Player/PlayerLogs.cpp
    Applications/Player/PlayerFrame.cpp
    Applications/Player/PlayerSettings.cpp
    Applications/Player/PlayerActions.cpp
    Applications/Player/LoopbackServer.cpp
    Applications/Player/DevSession.cpp
    Applications/Player/PlayerDevSession.cpp
)
set(PRISMATIX_PLAYER_VARIANT_SOURCES
    Applications/Player/PlayerBoot.cpp
    Applications/Player/PlayerInit.cpp
    Applications/Player/PlayerMainLoop.cpp
    Applications/Player/QaIpc.cpp
)
function(prismatix_add_player target qa_hooks)
    set(_player_sources ${PRISMATIX_PLAYER_COMMON_SOURCES} ${PRISMATIX_PLAYER_VARIANT_SOURCES})
    if(ANDROID)
        # SDL's Java glue (SDLActivity) loads the game as libmain.so and
        # calls its SDL_main; see docs/shipping.md (Android). The shipped and QA Players
        # both use that name, so they build into separate directories. Each
        # directory gets everything the APK's lib/<abi>/ needs (libmain.so
        # plus the shared FFmpeg libraries) and prismatix-player.json, which
        # `prismatix pack --target android` checks.
        add_library(${target} SHARED ${_player_sources})
        if(qa_hooks)
            set(_player_variant qa)
        else()
            set(_player_variant shipped)
        endif()
        set(_player_dir
            "${CMAKE_BINARY_DIR}/android/${_player_variant}/${CMAKE_ANDROID_ARCH_ABI}")
        set_target_properties(${target} PROPERTIES
            OUTPUT_NAME main
            LIBRARY_OUTPUT_DIRECTORY "${_player_dir}")
        file(WRITE "${_player_dir}/prismatix-player.json"
            "{\"format\": \"PrismatiXAndroidPlayer\", \"variant\": \"${_player_variant}\", "
            "\"abi\": \"${CMAKE_ANDROID_ARCH_ABI}\", \"sdlVersion\": \"${SDL3_VERSION}\"}\n")
        # The APK gets a stripped libmain.so (the unstripped one is ~250 MB);
        # symbols/<abi>/libmain.so keeps the debug info for ndk-stack.
        set(_symbols_dir
            "${CMAKE_BINARY_DIR}/android/${_player_variant}/symbols/${CMAKE_ANDROID_ARCH_ABI}")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_symbols_dir}"
            COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:${target}>" "${_symbols_dir}/"
            COMMAND "${CMAKE_STRIP}" --strip-unneeded "$<TARGET_FILE:${target}>"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                ${PRISMATIX_ANDROID_SHARED_LIBRARIES} "${_player_dir}"
            VERBATIM)
    else()
        if(NOT TARGET PrismatiXPlayerCommon)
            foreach(_source IN LISTS PRISMATIX_PLAYER_COMMON_SOURCES)
                file(READ "${CMAKE_CURRENT_SOURCE_DIR}/${_source}" _text)
                if(_text MATCHES "PRISMATIX_QA_HOOKS|kQaHooks|PX_QA_ENV")
                    message(FATAL_ERROR "${_source} reads PRISMATIX_QA_HOOKS, so it differs between "
                        "PrismatiXPlayer and PrismatiXPlayerQA: move it to PRISMATIX_PLAYER_VARIANT_SOURCES "
                        "in PrismatiXEngine/CMakeLists.txt")
                endif()
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_source}")
            endforeach()
            add_library(PrismatiXPlayerCommon OBJECT ${PRISMATIX_PLAYER_COMMON_SOURCES})
            target_link_libraries(PrismatiXPlayerCommon PUBLIC PrismatiXRuntime)
            if(MSVC)
                # See /bigobj below.
                target_compile_options(PrismatiXPlayerCommon PRIVATE /bigobj)
            endif()
            if(WIN32)
                # ws2_32: the loopback channels (QA IPC, development session).
                target_link_libraries(PrismatiXPlayerCommon PUBLIC sapi ws2_32)
            endif()
            prismatix_configure_target(PrismatiXPlayerCommon)
            prismatix_use_pch(PrismatiXPlayerCommon PrismatiXPch)
            prismatix_unity_build(PrismatiXPlayerCommon)
        endif()
        add_executable(${target} ${PRISMATIX_PLAYER_VARIANT_SOURCES})
        target_link_libraries(${target} PRIVATE PrismatiXPlayerCommon)
        prismatix_use_pch(${target} PrismatiXPch)
        prismatix_unity_build(${target})
        if(WIN32 AND NOT qa_hooks)
            # A shipped game opens no console window: SDL_main provides
            # WinMain. PlayerMain.cpp attaches to a launching terminal's
            # console, and `--console` opens one (docs/shipping.md). The QA
            # Player, Packager and PreviewHost stay console programs because
            # tests and CI read their output.
            set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE TRUE)
        endif()
    endif()
    target_link_libraries(${target} PRIVATE PrismatiXRuntime)
    target_compile_definitions(${target} PRIVATE PRISMATIX_QA_HOOKS=${qa_hooks})
    if(MSVC)
        # PlayerApp integrates the complete shipped-player surface and is built
        # from several translation units (Applications/Player/Player*.cpp).
        # Async preload state can push debug builds beyond COFF's default
        # section count, so use MSVC's extended object format.
        target_compile_options(${target} PRIVATE /bigobj)
    endif()
    # A packed game ships the libraries its Player loads (the Packager reads
    # the Player's imports, Engine/SDK/RuntimeLibraries.cpp). The Player links
    # PrismatiXSDK for package verification, and with it the Packager's shader
    # compilers (SDL_shadercross, dxcompiler), which it never calls. Keep only
    # the libraries it uses in every configuration: MSVC drops unreferenced
    # imports only with /OPT:REF (off by default in Debug and RelWithDebInfo),
    # and an ELF link records every shared library it is given unless
    # --as-needed. On macOS the shader compilers are static libraries (no
    # DXC), so nothing is to drop; -dead_strip_dylibs also dropped libavcodec
    # and libavutil from the Player's load commands, and the LGPL check
    # (scripts/check-lgpl-linkage.mjs) requires the Player to load each.
    if(MSVC)
        target_link_options(${target} PRIVATE /OPT:REF /INCREMENTAL:NO)
    elseif(UNIX AND NOT APPLE AND NOT ANDROID)
        target_link_options(${target} PRIVATE LINKER:--as-needed)
    endif()
    if(WIN32)
        # ws2_32: the loopback channels (QA IPC, development session).
        target_link_libraries(${target} PRIVATE sapi ws2_32)
    endif()
    prismatix_configure_target(${target})
endfunction()
prismatix_add_player(PrismatiXPlayer 0)
prismatix_add_player(PrismatiXPlayerQA 1)
if(IOS)
    # The Players as iOS app bundles (experimental; docs/shipping.md, iOS).
    include("${CMAKE_SOURCE_DIR}/cmake/PrismatiXIOS.cmake")
    prismatix_ios_player_bundle(PrismatiXPlayer shipped)
    prismatix_ios_player_bundle(PrismatiXPlayerQA qa)
endif()
if(ANDROID)
    # The native extension fixture the desktop tests load, built for a
    # device run (docs/native-extensions.md (Android)); only on request.
    add_library(PrismatiXTestNativePlugin SHARED EXCLUDE_FROM_ALL
        Tests/Fixtures/NativePlugin/TestNativePlugin.c)
    target_include_directories(PrismatiXTestNativePlugin PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    set_target_properties(PrismatiXTestNativePlugin PROPERTIES
        C_VISIBILITY_PRESET hidden
        LIBRARY_OUTPUT_DIRECTORY
            "${CMAKE_BINARY_DIR}/android/fixtures/${CMAKE_ANDROID_ARCH_ABI}")
endif()

# Everything below is desktop tooling and its install layout. An Android or
# iOS build produces only the Players; packaging stays on the host.
if(NOT ANDROID AND NOT IOS)
# distribution.transcode: PNG to WebP, Ogg Vorbis/WAV to Ogg Opus or Vorbis.
add_library(PrismatiXMediaTranscoder STATIC Applications/Packager/MediaTranscoder.cpp)
target_include_directories(PrismatiXMediaTranscoder PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(PrismatiXMediaTranscoder PRIVATE
    SDL3::SDL3 SDL3_image::SDL3_image nlohmann_json::nlohmann_json)
if(TARGET WebP::webp AND TARGET Ogg::ogg AND TARGET Vorbis::vorbisenc AND
   TARGET Vorbis::vorbisfile AND TARGET Opus::opus)
    target_link_libraries(PrismatiXMediaTranscoder PRIVATE
        WebP::webp Ogg::ogg Vorbis::vorbisenc Vorbis::vorbisfile Opus::opus)
    target_compile_definitions(PrismatiXMediaTranscoder PRIVATE PRISMATIX_MEDIA_ENCODERS=1)
    set(PRISMATIX_MEDIA_ENCODERS_FOUND TRUE)
else()
    message(STATUS "WebP/Vorbis/Opus encoders not found: the Packager cannot transcode media")
    target_compile_definitions(PrismatiXMediaTranscoder PRIVATE PRISMATIX_MEDIA_ENCODERS=0)
endif()
prismatix_configure_target(PrismatiXMediaTranscoder)
prismatix_use_pch(PrismatiXMediaTranscoder PrismatiXPch)

add_executable(PrismatiXPackager Applications/PackagerMain.cpp)
target_link_libraries(PrismatiXPackager PRIVATE PrismatiXPackagerSDK PrismatiXRuntime
    PrismatiXMediaTranscoder)
prismatix_configure_target(PrismatiXPackager)
prismatix_use_pch(PrismatiXPackager PrismatiXPch)

add_executable(PrismatiXPreviewHost
    Applications/PreviewHostMain.cpp
    Applications/PreviewHost/PreviewHost.cpp
    Applications/PreviewHost/PreviewHostApply.cpp
    Applications/PreviewHost/PreviewHostProject.cpp
    Applications/PreviewHost/PreviewHostRequests.cpp)
target_link_libraries(PrismatiXPreviewHost PRIVATE PrismatiXRuntime)
prismatix_configure_target(PrismatiXPreviewHost)
prismatix_use_pch(PrismatiXPreviewHost PrismatiXPch)
if(WIN32)
    target_link_libraries(PrismatiXPreviewHost PRIVATE sapi)
endif()
add_executable(PrismatiXUiTypeManifest Applications/UiTypeManifestMain.cpp)
target_link_libraries(PrismatiXUiTypeManifest PRIVATE PrismatiXRuntime)
prismatix_configure_target(PrismatiXUiTypeManifest)
prismatix_use_pch(PrismatiXUiTypeManifest PrismatiXPch)
set(PRISMATIX_UI_TYPE_MANIFEST
    "${CMAKE_CURRENT_BINARY_DIR}/PrismatiXUiTypeRegistry.json")
add_custom_command(
    OUTPUT "${PRISMATIX_UI_TYPE_MANIFEST}"
    COMMAND $<TARGET_FILE:PrismatiXUiTypeManifest>
            "${PRISMATIX_UI_TYPE_MANIFEST}"
    DEPENDS PrismatiXUiTypeManifest
    COMMENT "Exporting the versioned UI TypeRegistry contract"
    VERBATIM
)
add_custom_target(PrismatiXUiTypeRegistryManifest ALL
                  DEPENDS "${PRISMATIX_UI_TYPE_MANIFEST}")
# Building a single native tool must refresh the UI contract that the CLI
# discovers beside it. Otherwise an old JSON manifest can reject properties
# supported by the newly linked Player/PreviewHost.
add_dependencies(PrismatiXPackager PrismatiXUiTypeRegistryManifest)
add_dependencies(PrismatiXPlayer PrismatiXUiTypeRegistryManifest)
add_dependencies(PrismatiXPlayerQA PrismatiXUiTypeRegistryManifest)
add_dependencies(PrismatiXPreviewHost PrismatiXUiTypeRegistryManifest)
# The built-in screens as .pxui documents, for `prismatix eject ui`.
set(PRISMATIX_BUILTIN_UI_DIR "${CMAKE_CURRENT_BINARY_DIR}/BuiltinUI")
add_custom_command(
    OUTPUT "${PRISMATIX_BUILTIN_UI_DIR}/title.pxui"
    COMMAND $<TARGET_FILE:PrismatiXUiTypeManifest> --builtin-ui "${PRISMATIX_BUILTIN_UI_DIR}"
    DEPENDS PrismatiXUiTypeManifest
    COMMENT "Exporting the built-in UI screens"
    VERBATIM
)
add_custom_target(PrismatiXBuiltinUiScreens ALL
                  DEPENDS "${PRISMATIX_BUILTIN_UI_DIR}/title.pxui")
add_dependencies(PrismatiXPreviewHost PrismatiXBuiltinUiScreens)
install(DIRECTORY "${PRISMATIX_BUILTIN_UI_DIR}/"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/PrismatiX/BuiltinUI
    COMPONENT PrismatiXRuntime
)
add_executable(PrismatiXInputKeyManifest Applications/InputKeyManifestMain.cpp)
target_link_libraries(PrismatiXInputKeyManifest PRIVATE PrismatiXRuntime)
prismatix_configure_target(PrismatiXInputKeyManifest)
prismatix_use_pch(PrismatiXInputKeyManifest PrismatiXPch)
set(PRISMATIX_INPUT_KEY_MANIFEST
    "${CMAKE_CURRENT_BINARY_DIR}/PrismatiXInputKeyRegistry.json")
add_custom_command(
    OUTPUT "${PRISMATIX_INPUT_KEY_MANIFEST}"
    COMMAND $<TARGET_FILE:PrismatiXInputKeyManifest>
            "${PRISMATIX_INPUT_KEY_MANIFEST}"
    DEPENDS PrismatiXInputKeyManifest
    COMMENT "Exporting the native input key-name contract"
    VERBATIM
)
add_custom_target(PrismatiXInputKeyRegistryManifest ALL
                  DEPENDS "${PRISMATIX_INPUT_KEY_MANIFEST}")
add_dependencies(PrismatiXPackager PrismatiXInputKeyRegistryManifest)
add_dependencies(PrismatiXPlayer PrismatiXInputKeyRegistryManifest)
add_dependencies(PrismatiXPlayerQA PrismatiXInputKeyRegistryManifest)
add_dependencies(PrismatiXPreviewHost PrismatiXInputKeyRegistryManifest)
install(FILES "${PRISMATIX_INPUT_KEY_MANIFEST}"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/PrismatiX
    COMPONENT PrismatiXRuntime
)
install(FILES "${PRISMATIX_UI_TYPE_MANIFEST}"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/PrismatiX
    COMPONENT PrismatiXRuntime
)
add_executable(PrismatiXSDKReference Applications/SDKReferenceMain.cpp)
target_link_libraries(PrismatiXSDKReference PRIVATE PrismatiXSDK)
prismatix_configure_target(PrismatiXSDKReference)
prismatix_use_pch(PrismatiXSDKReference PrismatiXPch)
set(PRISMATIX_SDK_REFERENCE
    "${CMAKE_CURRENT_BINARY_DIR}/PrismatiXSDKReference.md")
add_custom_command(
    OUTPUT "${PRISMATIX_SDK_REFERENCE}"
    COMMAND $<TARGET_FILE:PrismatiXSDKReference>
            "${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/contract-manifest.json"
            "${PRISMATIX_UI_TYPE_MANIFEST}"
            "${PRISMATIX_SDK_REFERENCE}"
    DEPENDS PrismatiXSDKReference
            "${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/contract-manifest.json"
            "${PRISMATIX_UI_TYPE_MANIFEST}"
    COMMENT "Generating the SDK reference from contracts and UI TypeRegistry"
    VERBATIM
)
add_custom_target(PrismatiXSDKReferenceDocument ALL
                  DEPENDS "${PRISMATIX_SDK_REFERENCE}")
if(UNIX)
    if(APPLE)
        set(_PRISMATIX_RUNTIME_RPATH "@loader_path")
    else()
        set(_PRISMATIX_RUNTIME_RPATH "$ORIGIN")
    endif()
    set_target_properties(PrismatiXPackager PrismatiXPreviewHost PrismatiXPlayer PrismatiXPlayerQA
        PROPERTIES INSTALL_RPATH "${_PRISMATIX_RUNTIME_RPATH}")
    # A packed game keeps its libraries in <Name>.app/Contents/Frameworks
    # (macOS) or lib/ (Linux); the installed runtime keeps them beside the
    # Player. DT_RPATH rather than DT_RUNPATH, so libraries in lib/ also find
    # each other through the executable's search path.
    if(APPLE)
        set_property(TARGET PrismatiXPlayer PrismatiXPlayerQA APPEND PROPERTY INSTALL_RPATH
            "@executable_path/../Frameworks")
    else()
        set_property(TARGET PrismatiXPlayer PrismatiXPlayerQA APPEND PROPERTY INSTALL_RPATH "$ORIGIN/lib")
        target_link_options(PrismatiXPlayer PRIVATE "LINKER:--disable-new-dtags")
        target_link_options(PrismatiXPlayerQA PRIVATE "LINKER:--disable-new-dtags")
    endif()
    install(TARGETS PrismatiXPackager PrismatiXPreviewHost PrismatiXPlayer
        RUNTIME_DEPENDENCY_SET PrismatiXRuntimeDependencies
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT PrismatiXRuntime
    )
    set(_PRISMATIX_RUNTIME_DEPENDENCY_DIRECTORIES)
    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
        list(APPEND _PRISMATIX_RUNTIME_DEPENDENCY_DIRECTORIES
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin"
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib")
    endif()
    install(RUNTIME_DEPENDENCY_SET PrismatiXRuntimeDependencies
        DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT PrismatiXRuntime
        DIRECTORIES ${_PRISMATIX_RUNTIME_DEPENDENCY_DIRECTORIES}
        PRE_EXCLUDE_REGEXES
            "^api-ms-" "^ext-ms-"
        POST_EXCLUDE_REGEXES
            "^/lib/" "^/lib64/" "^/usr/lib/" "^/System/Library/"
    )
else()
    install(TARGETS PrismatiXPackager PrismatiXPreviewHost PrismatiXPlayer
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT PrismatiXRuntime
    )
endif()
# The QA Player, laid out like the shipped one, only through the PrismatiXQA
# component and never with a plain `cmake --install`: CI packs it as another
# platform's Player to launch cross-packed games on their own systems
# (.github/workflows/ci.yml, cross-pack-launch). Games never ship it.
install(TARGETS PrismatiXPlayerQA
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT PrismatiXQA EXCLUDE_FROM_ALL
)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/install/runtime-manifest.json"
    "${CMAKE_CURRENT_BINARY_DIR}/release-inventory.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/../LICENSE"
    "${CMAKE_CURRENT_SOURCE_DIR}/../THIRD_PARTY_NOTICES.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/../ASSET_PROVENANCE.json"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/PrismatiX
    COMPONENT PrismatiXRuntime
)
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/../docs/releases/delivery-contract.md"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/PrismatiX/docs/releases
    COMPONENT PrismatiXRuntime
)
if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
    # Exactly the libraries the Player, Packager and Preview host load
    # (imports and delay-loads, through each other) and the notices of the
    # code they carry, from cmake/PrismatiXRuntimeNotices.cmake, on every
    # desktop platform (Linux and macOS: UNVERIFIED, written on Windows; CI's
    # check-package-notices step packs a game there and fails without a map).
    # The build tree gets the same share/PrismatiX beside its executables'
    # folder, so a pack from it writes the same Notices/ as one from an
    # installed runtime.
    file(READ "${PROJECT_SOURCE_DIR}/vcpkg-configuration.json" _PRISMATIX_VCPKG_CONFIGURATION)
    string(JSON PRISMATIX_VCPKG_BASELINE GET "${_PRISMATIX_VCPKG_CONFIGURATION}" default-registry baseline)
    if(WIN32)
        set(_PRISMATIX_NOTICE_PLATFORM windows)
        get_filename_component(_PRISMATIX_LINKER_DIR "${CMAKE_LINKER}" DIRECTORY)
        find_program(PRISMATIX_DUMPBIN dumpbin HINTS "${_PRISMATIX_LINKER_DIR}" REQUIRED)
        # Windows installs the libraries itself; Linux and macOS through the
        # runtime dependency set above.
        set(_PRISMATIX_NOTICE_INSTALL_BIN "\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}")
    elseif(APPLE)
        set(_PRISMATIX_NOTICE_PLATFORM macos)
        set(PRISMATIX_DUMPBIN "")
        set(_PRISMATIX_NOTICE_INSTALL_BIN "")
    else()
        set(_PRISMATIX_NOTICE_PLATFORM linux)
        set(PRISMATIX_DUMPBIN "")
        set(_PRISMATIX_NOTICE_INSTALL_BIN "")
    endif()
    if(DEFINED Z_VCPKG_ROOT_DIR)
        set(_PRISMATIX_VCPKG_ROOT "${Z_VCPKG_ROOT_DIR}")
    else()
        set(_PRISMATIX_VCPKG_ROOT "$ENV{VCPKG_ROOT}")
    endif()
    # vcpkg ports compiled into the Player itself on every platform (no
    # library of their own); on Linux and macOS every port the manifest names
    # but the LGPL ones links statically too (PX_PLAYER_PORTS).
    set(PRISMATIX_PLAYER_STATIC_PORTS libunibreak mbedtls nlohmann-json)
    # Ports under the LGPL: shared libraries a player can replace (LGPL-SOURCE.txt).
    set(PRISMATIX_LGPL_PORTS ffmpeg fribidi)
    file(READ "${PROJECT_SOURCE_DIR}/vcpkg.json" _PRISMATIX_VCPKG_MANIFEST)
    string(JSON _PRISMATIX_DEPENDENCY_COUNT LENGTH "${_PRISMATIX_VCPKG_MANIFEST}" dependencies)
    math(EXPR _PRISMATIX_DEPENDENCY_LAST "${_PRISMATIX_DEPENDENCY_COUNT} - 1")
    set(PRISMATIX_PLAYER_PORTS)
    foreach(_PRISMATIX_INDEX RANGE 0 ${_PRISMATIX_DEPENDENCY_LAST})
        string(JSON _PRISMATIX_KIND TYPE "${_PRISMATIX_VCPKG_MANIFEST}" dependencies ${_PRISMATIX_INDEX})
        if(_PRISMATIX_KIND STREQUAL "STRING")
            string(JSON _PRISMATIX_PORT GET "${_PRISMATIX_VCPKG_MANIFEST}" dependencies ${_PRISMATIX_INDEX})
        else()
            string(JSON _PRISMATIX_PORT GET "${_PRISMATIX_VCPKG_MANIFEST}" dependencies ${_PRISMATIX_INDEX} name)
            # A host tool (SDL_shadercross) builds shaders; it never ships.
            string(JSON _PRISMATIX_HOST ERROR_VARIABLE _PRISMATIX_NO_HOST
                GET "${_PRISMATIX_VCPKG_MANIFEST}" dependencies ${_PRISMATIX_INDEX} host)
            if(_PRISMATIX_HOST STREQUAL "ON")
                continue()
            endif()
        endif()
        list(APPEND PRISMATIX_PLAYER_PORTS "${_PRISMATIX_PORT}")
    endforeach()
    list(JOIN PRISMATIX_PLAYER_STATIC_PORTS "$<SEMICOLON>" _PRISMATIX_STATIC_ARG)
    list(JOIN PRISMATIX_PLAYER_PORTS "$<SEMICOLON>" _PRISMATIX_PORTS_ARG)
    list(JOIN PRISMATIX_LGPL_PORTS "$<SEMICOLON>" _PRISMATIX_LGPL_ARG)
    set(_PRISMATIX_NOTICE_ARGS
        "-DPX_PLATFORM=${_PRISMATIX_NOTICE_PLATFORM}"
        "-DPX_PLAYER_STATIC=${_PRISMATIX_STATIC_ARG}" "-DPX_PLAYER_PORTS=${_PRISMATIX_PORTS_ARG}"
        "-DPX_LGPL_PORTS=${_PRISMATIX_LGPL_ARG}"
        "-DPX_VCPKG_INSTALLED=${VCPKG_INSTALLED_DIR}" "-DPX_TRIPLET=${VCPKG_TARGET_TRIPLET}"
        "-DPX_VCPKG_ROOT=${_PRISMATIX_VCPKG_ROOT}"
        "-DPX_BASELINE=${PRISMATIX_VCPKG_BASELINE}" "-DPX_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DPX_INVENTORY=${CMAKE_CURRENT_BINARY_DIR}/release-inventory.json"
        "-DPX_WORK_DIR=${PROJECT_BINARY_DIR}/notice-work"
        "-DPX_QUICKJS_DIR=${quickjs_ng_SOURCE_DIR}" "-DPX_DUMPBIN=${PRISMATIX_DUMPBIN}")
    set(_PRISMATIX_BUILD_SHARE "${PROJECT_BINARY_DIR}/share/PrismatiX")
    file(GLOB _PRISMATIX_BUNDLED_NOTICES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/cmake/bundled-notices/*")
    add_custom_target(PrismatiXRuntimeNotices ALL
        COMMAND ${CMAKE_COMMAND} ${_PRISMATIX_NOTICE_ARGS}
            "-DPX_EXECUTABLES=$<TARGET_FILE:PrismatiXPlayer>$<SEMICOLON>$<TARGET_FILE:PrismatiXPackager>$<SEMICOLON>$<TARGET_FILE:PrismatiXPreviewHost>"
            "-DPX_PLAYER=$<TARGET_FILE:PrismatiXPlayer>" "-DPX_SHARE=${_PRISMATIX_BUILD_SHARE}" "-DPX_BIN="
            -P "${PROJECT_SOURCE_DIR}/cmake/PrismatiXRuntimeNotices.cmake"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
            "${PROJECT_SOURCE_DIR}/ASSET_PROVENANCE.json" "${CMAKE_CURRENT_BINARY_DIR}/release-inventory.json"
            "${_PRISMATIX_BUILD_SHARE}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${PROJECT_SOURCE_DIR}/docs/releases/delivery-contract.md" "${_PRISMATIX_BUILD_SHARE}/docs/releases/delivery-contract.md"
        DEPENDS "${PROJECT_SOURCE_DIR}/cmake/PrismatiXRuntimeNotices.cmake" ${_PRISMATIX_BUNDLED_NOTICES}
        COMMENT "Collecting the runtime libraries' notices"
        VERBATIM)
    add_dependencies(PrismatiXRuntimeNotices PrismatiXPlayer PrismatiXPackager PrismatiXPreviewHost
        PrismatiXReleaseInventory)
    set(_PRISMATIX_INSTALLED_BIN "\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}")
    set(_PRISMATIX_EXE "${CMAKE_EXECUTABLE_SUFFIX}")
    string(CONCAT _PRISMATIX_INSTALLED_EXECUTABLES
        "${_PRISMATIX_INSTALLED_BIN}/PrismatiXPlayer${_PRISMATIX_EXE};"
        "${_PRISMATIX_INSTALLED_BIN}/PrismatiXPackager${_PRISMATIX_EXE};"
        "${_PRISMATIX_INSTALLED_BIN}/PrismatiXPreviewHost${_PRISMATIX_EXE}")
    install(CODE "
        set(PX_PLATFORM \"${_PRISMATIX_NOTICE_PLATFORM}\")
        set(PX_EXECUTABLES \"${_PRISMATIX_INSTALLED_EXECUTABLES}\")
        set(PX_PLAYER \"${_PRISMATIX_INSTALLED_BIN}/PrismatiXPlayer${_PRISMATIX_EXE}\")
        set(PX_SHARE \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/PrismatiX\")
        set(PX_BIN \"${_PRISMATIX_NOTICE_INSTALL_BIN}\")
        set(PX_VCPKG_INSTALLED \"${VCPKG_INSTALLED_DIR}\")
        set(PX_TRIPLET \"${VCPKG_TARGET_TRIPLET}\")
        set(PX_VCPKG_ROOT \"${_PRISMATIX_VCPKG_ROOT}\")
        set(PX_BASELINE \"${PRISMATIX_VCPKG_BASELINE}\")
        set(PX_SOURCE_DIR \"${PROJECT_SOURCE_DIR}\")
        set(PX_INVENTORY \"${CMAKE_CURRENT_BINARY_DIR}/release-inventory.json\")
        set(PX_WORK_DIR \"${PROJECT_BINARY_DIR}/notice-work\")
        set(PX_QUICKJS_DIR \"${quickjs_ng_SOURCE_DIR}\")
        set(PX_DUMPBIN \"${PRISMATIX_DUMPBIN}\")
        set(PX_PLAYER_STATIC \"${PRISMATIX_PLAYER_STATIC_PORTS}\")
        set(PX_PLAYER_PORTS \"${PRISMATIX_PLAYER_PORTS}\")
        set(PX_LGPL_PORTS \"${PRISMATIX_LGPL_PORTS}\")
        include(\"${PROJECT_SOURCE_DIR}/cmake/PrismatiXRuntimeNotices.cmake\")
    " COMPONENT PrismatiXRuntime)
endif()
endif()  # NOT ANDROID AND NOT IOS
endif()

# The WASM Preview: its exports (PreviewWasmMain.cpp) and the preview session
# behind them (Applications/PreviewWasm). The native compile test below builds
# the same sources.
set(PRISMATIX_PREVIEW_WASM_SOURCES
    Applications/PreviewWasmMain.cpp
    Applications/PreviewWasm/WasmPreview.cpp
    Applications/PreviewWasm/WasmPreviewApply.cpp
    Applications/PreviewWasm/WasmPreviewControl.cpp
    Applications/PreviewWasm/WasmPreviewUi.cpp
)

if(PRISMATIX_BUILD_WASM_PREVIEW)
    add_executable(PrismatiXPreviewWasm
        ${PRISMATIX_PREVIEW_WASM_SOURCES}
        Engine/Runtime.cpp
        Engine/Platform/AppLifecycle.cpp
        Engine/Platform/FramePacer.cpp
        Engine/Platform/Input.cpp
        Engine/Platform/TouchGestures.cpp
        Engine/Platform/Window.cpp
        Engine/IO/FileSource.cpp
        Engine/IO/VFS.cpp
    )
    prismatix_configure_target(PrismatiXPreviewWasm)
    target_compile_definitions(PrismatiXPreviewWasm PRIVATE
        PRISMATIX_PREVIEW_WASM=1)
    target_link_libraries(PrismatiXPreviewWasm PRIVATE
        PrismatiXRuntimeCore)
    set_target_properties(PrismatiXPreviewWasm PROPERTIES
        OUTPUT_NAME "prismatix-preview"
        SUFFIX ".mjs"
    )
    target_link_options(PrismatiXPreviewWasm PRIVATE
        "-sMODULARIZE=1"
        "-sEXPORT_ES6=1"
        "-sEXPORT_NAME=createPrismatiXPreview"
        "-sALLOW_MEMORY_GROWTH=1"
        # Wasm memory never shrinks: grow by 1% past what is asked, not the
        # default 20% (50 MB of committed memory on a large story's heap).
        "-sMEMORY_GROWTH_GEOMETRIC_STEP=0.01"
        # As the Web Player: font, layout and UI code recurse deeper than
        # Emscripten's default 64 KiB stack.
        "-sSTACK_SIZE=1048576"
        "-sENVIRONMENT=web,worker,node"
        "-sFILESYSTEM=1"
        "-sNO_EXIT_RUNTIME=0"
        "$<$<CONFIG:Release>:-O3>"
        "$<$<CONFIG:Release>:-gsource-map>"
        "-sEXPORTED_RUNTIME_METHODS=['cwrap','UTF8ToString','FS','HEAPU8','HEAPU32']"
        "-sEXPORTED_FUNCTIONS=['_malloc','_free','_px_preview_create','_px_preview_apply','_px_preview_stage_runtime_ir','_px_preview_patch','_px_preview_control','_px_preview_resize','_px_preview_tick','_px_preview_frame','_px_preview_drain_events','_px_preview_test_conformance','_px_preview_destroy']"
        "SHELL:--embed-file \"${PROJECT_SOURCE_DIR}/Resources/Fonts/NotoSansTC-Bold.ttf@/project/Resources/Fonts/NotoSansTC-Bold.ttf\""
        "--source-map-base" "./"
    )
    add_custom_command(TARGET PrismatiXPreviewWasm POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_BINARY_DIR}/preview-contract.json"
            "$<TARGET_FILE_DIR:PrismatiXPreviewWasm>/preview-contract.json"
        VERBATIM)
    if(BUILD_TESTING AND CMAKE_CROSSCOMPILING_EMULATOR)
        # The built module itself, in Node (emcmake's emulator): protocol,
        # Unicode parity and the memory surface the Studio draws with.
        add_test(NAME PrismatiX.Preview.WasmModule
                 COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR}
                         "${PROJECT_SOURCE_DIR}/scripts/test-wasm-preview.mjs"
                         "$<TARGET_FILE:PrismatiXPreviewWasm>")
        set_tests_properties(PrismatiX.Preview.WasmModule
                             PROPERTIES LABELS "preview;wasm;contract;memory")
    endif()
endif()

if(PRISMATIX_BUILD_WASM_PLAYER)
    option(PRISMATIX_WEB_DIAGNOSTICS "Keep Web Player function names and runtime assertions" OFF)
    target_compile_definitions(PrismatiXRuntimeCore PRIVATE PRISMATIX_WEB_PLAYER=1)
    if(PRISMATIX_WEB_RENDERER STREQUAL "webgpu")
        # The WebGPU renderer runs the desktop Compositor2D path on SDL_GPU. Its
        # built-in compositor shader is the Naga WGSL of the native
        # SPIR-V, rebound for SDL_GPU's WebGPU backend. It is generated and
        # checked by scripts/build-wasm-player.mjs.
        set(PRISMATIX_WEBGPU_SHADER_CPP "${CMAKE_CURRENT_BINARY_DIR}/generated/BuiltInWebGpuShaders.generated.cpp")
        file(READ "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Builtin/webgpu/compositor.frag.wgsl" PRISMATIX_WGSL_COMPOSITOR)
        file(CONFIGURE OUTPUT "${PRISMATIX_WEBGPU_SHADER_CPP}" CONTENT [=[
namespace px::graphics {
extern const char kBuiltInCompositorWgsl[] = R"PXWGSL(@PRISMATIX_WGSL_COMPOSITOR@)PXWGSL";
}
]=] @ONLY)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Builtin/webgpu/compositor.frag.wgsl")
        target_sources(PrismatiXRuntimeCore PRIVATE "${PRISMATIX_WEBGPU_SHADER_CPP}")
        target_compile_definitions(PrismatiXRuntimeCore PRIVATE PRISMATIX_WEB_WEBGPU=1)
    endif()
    file(GLOB_RECURSE PRISMATIX_WEB_PLATFORM_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Engine/IO/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Platform/*.cpp")
    add_library(PrismatiXRuntimePlatformWeb STATIC
        ${PRISMATIX_WEB_PLATFORM_SOURCES}
        Engine/Runtime.cpp
        Engine/Accessibility/SpeechService.cpp
        Engine/Accessibility/PlatformSemanticAdapter.cpp
        Engine/UI/UITypeManifest.cpp
        Engine/Progression/GameSettings.cpp
        Engine/Progression/GlobalProfileStore.cpp
        Engine/Progression/Persist.cpp
        Engine/Progression/SaveSystem.cpp
        Engine/Progression/SaveStageJson.cpp
        Engine/Progression/SaveAudioJson.cpp
        Engine/Progression/SnapshotSections.cpp
        Engine/Progression/RollbackHistory.cpp)
    target_compile_definitions(PrismatiXRuntimePlatformWeb PRIVATE PRISMATIX_WEB_PLAYER=1)
    target_include_directories(PrismatiXRuntimePlatformWeb PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/Engine)
    target_link_libraries(PrismatiXRuntimePlatformWeb PUBLIC
        PrismatiXRuntimeCore prismatix_mbedcrypto zstd::libzstd)
    target_link_libraries(PrismatiXRuntimeCore PRIVATE PrismatiXRuntimePlatformWeb)
    prismatix_configure_target(PrismatiXRuntimePlatformWeb)
    add_executable(PrismatiXPlayerWeb
        Applications/PlayerWasmMain.cpp
        Applications/Player/PlayerBoot.cpp
        Applications/Player/PlayerInit.cpp
        Applications/Player/PlayerLocale.cpp
        Applications/Player/PlayerSaves.cpp
        Applications/Player/PlayerBuiltinText.cpp
        Applications/Player/PlayerStartup.cpp
        Applications/Player/PlayerScreens.cpp
        Applications/Player/PlayerViewModels.cpp
        Applications/Player/PlayerOptions.cpp
        Applications/Player/PlayerLogs.cpp
        Applications/Player/PlayerFrame.cpp
        Applications/Player/PlayerMainLoop.cpp
        Applications/Player/PlayerActions.cpp
        Applications/Player/PlayerSettings.cpp
        Applications/Player/QaIpc.cpp
        Applications/Player/LoopbackServer.cpp
        Applications/Player/DevSession.cpp
        Applications/Player/PlayerDevSession.cpp)
    target_compile_definitions(PrismatiXPlayerWeb PRIVATE PRISMATIX_WEB_PLAYER=1 PRISMATIX_QA_HOOKS=0)
    if(PRISMATIX_WEB_RENDERER STREQUAL "webgpu")
        foreach(web_target PrismatiXRuntimePlatformWeb PrismatiXPlayerWeb)
            target_compile_definitions(${web_target} PRIVATE PRISMATIX_WEB_WEBGPU=1)
        endforeach()
    endif()
    target_link_libraries(PrismatiXPlayerWeb PRIVATE PrismatiXRuntimePlatformWeb)
    prismatix_configure_target(PrismatiXPlayerWeb)
    # The shipping Player catches malformed resources and persistence errors.
    # Emscripten otherwise strips C++ catch paths and aborts on those inputs.
    foreach(web_target PrismatiXRuntimeCore PrismatiXRuntimePlatformWeb PrismatiXPlayerWeb)
        target_compile_options(${web_target} PRIVATE -fexceptions)
    endforeach()
    set_target_properties(PrismatiXPlayerWeb PROPERTIES OUTPUT_NAME "prismatix-player" SUFFIX ".mjs")
    target_link_options(PrismatiXPlayerWeb PRIVATE
        -fexceptions
        "-sMODULARIZE=1" "-sEXPORT_ES6=1" "-sEXPORT_NAME=createPrismatiXPlayer"
        "-sALLOW_MEMORY_GROWTH=1" "-sMAXIMUM_MEMORY=2147483648"
        "-sSTACK_SIZE=1048576"
        "-sENVIRONMENT=web" "-sFILESYSTEM=1" "-sASYNCIFY=1"
        "-sASYNCIFY_STACK_SIZE=262144" "-sFORCE_FILESYSTEM=1"
        "-sMIN_WEBGL_VERSION=2" "-sMAX_WEBGL_VERSION=2"
        "-sEXIT_RUNTIME=0" "-lidbfs.js"
        "-sEXPORTED_RUNTIME_METHODS=['FS','ENV','callMain','stringToNewUTF8','requestFullscreen']"
        "-sEXPORTED_FUNCTIONS=['_main','_malloc','_free']")
    if(PRISMATIX_WEB_DIAGNOSTICS)
        target_link_options(PrismatiXPlayerWeb PRIVATE "--profiling-funcs" "-sASSERTIONS=1")
    endif()
    # Both renderers suspend through Asyncify: frame waits, remote reads and,
    # on WebGPU, the backend's adapter/device requests, fences and swapchain
    # acquires. JSPI would need wasm exceptions and wasm setjmp/longjmp in
    # every dependency and is missing from Safari (docs/web-export.md).
    message(STATUS "PrismatiX Web Player: renderer=${PRISMATIX_WEB_RENDERER} SDL=${PRISMATIX_WEB_SDL_COMMIT}")
endif()

if(BUILD_TESTING AND NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS)
    # Contract and integration tests use assert() as their executable test
    # primitive. Keep those checks active in Release/RelWithDebInfo quality
    # gates; otherwise NDEBUG removes both validation and assertion operands.
    if(MSVC)
        add_compile_options(/UNDEBUG)
    else()
        add_compile_options(-UNDEBUG)
    endif()

    # Test programs are linked into a few suite executables instead of one
    # executable each (cmake/PrismatiXTestSuites.cmake): a ctest entry runs
    # `<suite> <id>`, so each test keeps its own process, name, labels and
    # timeout. The suites keep the link dependencies their tests had:
    #   PrismatiXUnitTests             unit tests of one class or module
    #   PrismatiXContractTests         Runtime, UI and SDK contract tests (Runtime)
    #   PrismatiXSdkContractTests      the contract tests that link only PrismatiXSDK
    #   PrismatiXPreviewContractTests  the Preview contract tests that link only
    #                                  PrismatiXRuntimeCore, as the WASM Preview does
    #   PrismatiXIntegrationTests      integration and acceptance tests
    #   PrismatiXPackagerTests         Packager contract, branding and Player acceptance
    # Tests that stay executables of their own: PrismatiXVmRegistryTests
    # (documented `--write-manifest` tool), PrismatiXReleaseJourneyTests
    # (run by scripts/release-journey.mjs), PrismatiXPreviewWasmNativeCompileTests
    # (the real Preview entry point), the stress, performance and fuzz targets.
    include("${PROJECT_SOURCE_DIR}/cmake/PrismatiXTestSuites.cmake")
    prismatix_add_pch_host(PrismatiXTestPch "${CMAKE_CURRENT_SOURCE_DIR}")
    prismatix_add_test_suite(PrismatiXUnitTests LINK PrismatiXRuntime)
    prismatix_add_test_suite(PrismatiXContractTests LINK PrismatiXRuntime)
    prismatix_add_test_suite(PrismatiXSdkContractTests LINK PrismatiXSDK)
    prismatix_add_test_suite(PrismatiXPreviewContractTests LINK PrismatiXRuntimeCore)
    prismatix_add_test_suite(PrismatiXIntegrationTests LINK PrismatiXRuntime)
    if(WIN32)
        # ScriptNet's local HTTP server.
        target_link_libraries(PrismatiXIntegrationTests PRIVATE ws2_32)
    endif()
    prismatix_add_test_suite(PrismatiXPackagerTests
        LINK PrismatiXRuntime PrismatiXPackagerSDK)
    if(WIN32)
        target_link_libraries(PrismatiXPackagerTests PRIVATE psapi version user32 gdi32)
    endif()

    prismatix_suite_add_test(PrismatiXPreviewContractTests
        ID PreviewProtocol SOURCE Tests/PreviewProtocolTests.cpp
        NAME PrismatiX.Preview.WasmProtocol LABELS "preview;wasm;contract")

    prismatix_suite_add_test(PrismatiXContractTests
        ID PreviewSession SOURCE Tests/PreviewSessionContractTests.cpp
        NAME PrismatiX.SDK.PreviewSessionContract
        LABELS "sdk;preview;runtime;contract;checkpoint;seek")

    # Compile the real WASM entrypoint with the native toolchain as a fast
    # syntax/link gate when Emscripten is not installed on the workstation.
    # The Emscripten target remains the authoritative binary gate.
    add_executable(PrismatiXPreviewWasmNativeCompileTests
                   ${PRISMATIX_PREVIEW_WASM_SOURCES})
    target_link_libraries(PrismatiXPreviewWasmNativeCompileTests
                          PRIVATE PrismatiXRuntime)
    prismatix_configure_target(PrismatiXPreviewWasmNativeCompileTests)
    prismatix_use_pch(PrismatiXPreviewWasmNativeCompileTests PrismatiXTestPch)
    add_test(NAME PrismatiX.Preview.WasmEntrypointNativeCompile
             COMMAND PrismatiXPreviewWasmNativeCompileTests)
    set_tests_properties(PrismatiX.Preview.WasmEntrypointNativeCompile
                         PROPERTIES LABELS "preview;wasm;compile")

    prismatix_suite_add_test(PrismatiXPreviewContractTests
        ID LocalizationPreview SOURCE Tests/LocalizationPreviewContractTests.cpp
        NAME PrismatiX.Preview.LocalizationContract
        LABELS "preview;wasm;localization;contract")

    prismatix_suite_add_test(PrismatiXPreviewContractTests
        ID UiSamplePreview SOURCE Tests/UiSamplePreviewContractTests.cpp
        NAME PrismatiX.Preview.UiSampleContract
        LABELS "preview;wasm;ui;contract"
        DEFINITIONS PRISMATIX_REPOSITORY_DIR="${CMAKE_CURRENT_SOURCE_DIR}/..")

    prismatix_suite_add_test(PrismatiXPreviewContractTests
        ID ProgressionPreview SOURCE Tests/ProgressionPreviewContractTests.cpp
        NAME PrismatiX.Preview.ProgressionContract
        LABELS "preview;wasm;progression;contract")

    prismatix_suite_add_test(PrismatiXPackagerTests
        ID PackagerContract SOURCE Tests/PackagerContractTests.cpp
        NAME PrismatiX.SDK.PackagerContract
        LABELS "sdk;contract;packager;native"
        DEFINITIONS PRISMATIX_RESOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../Resources"
                    # Packs with the real Player beside the build's tool and
                    # test libraries, which a game must not ship.
                    PRISMATIX_TEST_PLAYER_EXECUTABLE="$<TARGET_FILE:PrismatiXPlayer>"
        DEPENDS PrismatiXPlayer)
    # Packs with the build tree's share/PrismatiX (its Notices/ source).
    if(TARGET PrismatiXRuntimeNotices)
        add_dependencies(PrismatiXPackagerTests PrismatiXRuntimeNotices)
    endif()
    # The one case that draws: a packaged custom effect on an SDL_GPU device.
    # Headless runs of the entry above skip its drawing half.
    add_test(NAME PrismatiX.SDK.PackagerContract.CustomEffectRender
             COMMAND PrismatiXPackagerTests PackagerContract)
    set_tests_properties(PrismatiX.SDK.PackagerContract.CustomEffectRender PROPERTIES
        LABELS "sdk;contract;packager;gpu;native" TIMEOUT 300
        ENVIRONMENT "PRISMATIX_TEST_CASE=CustomEffect_IsCompiledReflectedAndShipsWithoutSource")

    # Icons, version information and the per-platform distribution layouts.
    prismatix_suite_add_test(PrismatiXPackagerTests
        ID PackageBranding SOURCE Tests/PackageBrandingTests.cpp
        NAME PrismatiX.SDK.PackageBranding
        LABELS "sdk;contract;packager"
        ARGS $<TARGET_FILE:PrismatiXPlayer> $<TARGET_FILE:PrismatiXPlayerQA>)

    # Invoked by scripts/release-journey.mjs after public CLI packaging
    # (PrismatiX.SDK.ReleaseJourney below). It has no CTest entry of its own:
    # the verifier never synthesizes Runtime IR or bypasses the authoring path.
    add_executable(PrismatiXReleaseJourneyTests Tests/ReleaseJourneyTests.cpp)
    target_link_libraries(PrismatiXReleaseJourneyTests PRIVATE
                          PrismatiXRuntime PrismatiXPackagerSDK)
    prismatix_configure_target(PrismatiXReleaseJourneyTests)
    prismatix_use_pch(PrismatiXReleaseJourneyTests PrismatiXTestPch)

    prismatix_suite_add_test(PrismatiXContractTests
        ID CharacterResources SOURCE Tests/CharacterResourcesContractTests.cpp
        NAME PrismatiX.SDK.CharacterResourcesContract
        LABELS "sdk;runtime;contract;characters")

    prismatix_suite_add_test(PrismatiXContractTests
        ID GameCatalogResources SOURCE Tests/GameCatalogResourcesContractTests.cpp
        NAME PrismatiX.SDK.GameCatalogResourcesContract
        LABELS "sdk;runtime;contract;catalog")

    # The acceptance test launches the QA Player.
    add_dependencies(PrismatiXPackagerTests PrismatiXPlayerQA)
    # The journey itself is Tests/journeys/catalog.mjs, run by `prismatix
    # test` (packages/cli, built by `pnpm run build`) over the QA IPC.
    find_program(PRISMATIX_NODE_EXECUTABLE node)
    if(PRISMATIX_NODE_EXECUTABLE)
        add_test(NAME PrismatiX.SDK.PackageVerifierColdStart
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-package-verifier-cold-start.mjs"
                    $<TARGET_FILE:PrismatiXPackager>)
        # Each of its 33 fresh Packager processes verifies with four workers;
        # PROCESSORS keeps a parallel ctest from oversubscribing the machine.
        set_tests_properties(PrismatiX.SDK.PackageVerifierColdStart PROPERTIES
            LABELS "sdk;contract;packager;native" TIMEOUT 90 PROCESSORS 4)
        # V1 and V2 of Tests/Fixtures/ReleaseJourney through `prismatix
        # validate`, `build` and `pack`, then V1 saves upgraded by the V2
        # package's migration (scripts/release-journey.mjs).
        add_test(NAME PrismatiX.SDK.ReleaseJourney
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/release-journey.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --packager $<TARGET_FILE:PrismatiXPackager>
                    --player $<TARGET_FILE:PrismatiXPlayer>
                    --verifier $<TARGET_FILE:PrismatiXReleaseJourneyTests>)
        set_tests_properties(PrismatiX.SDK.ReleaseJourney PROPERTIES
            LABELS "sdk;e2e;packager;release;native" TIMEOUT 300 PROCESSORS 2)
        # A throwing engine.ready handler, a missing start-route template and
        # a damaged or missing Content.pdx: the packaged Player reports each
        # (PXPLAYER5031) and exits with 1 instead of crashing, and `prismatix
        # test` names the cause (scripts/test-player-boot-failure.mjs).
        add_test(NAME PrismatiX.Player.BootFailure
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-player-boot-failure.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --packager $<TARGET_FILE:PrismatiXPackager>
                    --player $<TARGET_FILE:PrismatiXPlayer>
                    --player-qa $<TARGET_FILE:PrismatiXPlayerQA>)
        set_tests_properties(PrismatiX.Player.BootFailure PROPERTIES
            LABELS "native;e2e;player" TIMEOUT 300 PROCESSORS 2)
        # The Story debugger over the native channels an editor uses: the
        # Preview Host's storyDebug request and the development Player of
        # `prismatix run --dev` (--debug, DevSession debug/debugEvents, a
        # --reuse reload keeping the breakpoints) (scripts/test-story-debugger.mjs).
        add_test(NAME PrismatiX.Preview.StoryDebugger
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-story-debugger.mjs"
                    --preview-host $<TARGET_FILE:PrismatiXPreviewHost>)
        set_tests_properties(PrismatiX.Preview.StoryDebugger PROPERTIES
            LABELS "preview;debugger;contract" TIMEOUT 120)
        # An extension's screens in the Preview Host as in the Player: the
        # Story runs on under a story overlay and a click advances it; a
        # screen's button runs the extension's Action
        # (scripts/test-preview-extension-screens.mjs).
        add_test(NAME PrismatiX.Preview.ExtensionScreens
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-preview-extension-screens.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --preview-host $<TARGET_FILE:PrismatiXPreviewHost>)
        set_tests_properties(PrismatiX.Preview.ExtensionScreens PROPERTIES
            LABELS "preview;extension;contract" TIMEOUT 180)
        # A screen previewed while the Story plays: the line's values, the
        # sample's over them and conditions on numbers comparing both
        # (scripts/test-preview-screen-values.mjs).
        add_test(NAME PrismatiX.Preview.ScreenValuesWhilePlaying
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-preview-screen-values.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --preview-host $<TARGET_FILE:PrismatiXPreviewHost>)
        set_tests_properties(PrismatiX.Preview.ScreenValuesWhilePlaying PROPERTIES
            LABELS "preview;contract" TIMEOUT 180)
        add_test(NAME PrismatiX.Player.StoryDebugger
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-story-debugger.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --packager $<TARGET_FILE:PrismatiXPackager>
                    --player $<TARGET_FILE:PrismatiXPlayer>)
        set_tests_properties(PrismatiX.Player.StoryDebugger PROPERTIES
            LABELS "native;e2e;player;debugger" TIMEOUT 300 PROCESSORS 2)
        # What follows the Story's end, played as a reader plays it: the title
        # by default, the last line with afterStoryEnd "stay"
        # (scripts/test-story-end.mjs).
        add_test(NAME PrismatiX.Player.StoryEnd
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-story-end.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --packager $<TARGET_FILE:PrismatiXPackager>
                    --player-qa $<TARGET_FILE:PrismatiXPlayerQA>)
        set_tests_properties(PrismatiX.Player.StoryEnd PROPERTIES
            LABELS "native;e2e;player" TIMEOUT 300 PROCESSORS 2)
        # Every save's picture is the Stage alone, however it is made
        # (scripts/test-save-thumbnails.mjs).
        add_test(NAME PrismatiX.Player.SaveThumbnails
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-save-thumbnails.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --packager $<TARGET_FILE:PrismatiXPackager>
                    --player-qa $<TARGET_FILE:PrismatiXPlayerQA>)
        set_tests_properties(PrismatiX.Player.SaveThumbnails PROPERTIES
            LABELS "native;e2e;player" TIMEOUT 300 PROCESSORS 2)
        # An extension's transition effect drawn and its playBytes heard in
        # a running game (scripts/test-extension-effect-audio.mjs).
        add_test(NAME PrismatiX.Player.ExtensionEffectAudio
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-extension-effect-audio.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --packager $<TARGET_FILE:PrismatiXPackager>
                    --player-qa $<TARGET_FILE:PrismatiXPlayerQA>)
        set_tests_properties(PrismatiX.Player.ExtensionEffectAudio PROPERTIES
            LABELS "native;e2e;player;gpu;extensions" TIMEOUT 300 PROCESSORS 2)
        # Every `extension create --template` validates, packs and plays as
        # created; the native one's library built by CMake from its own
        # CMakeLists.txt; [wave], [shake] and an extension's text tag move
        # their glyphs between frames (scripts/test-extension-templates.mjs).
        add_test(NAME PrismatiX.Player.ExtensionTemplates
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-extension-templates.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --packager $<TARGET_FILE:PrismatiXPackager>
                    --player-qa $<TARGET_FILE:PrismatiXPlayerQA>
                    --cmake "${CMAKE_COMMAND}")
        set_tests_properties(PrismatiX.Player.ExtensionTemplates PROPERTIES
            LABELS "native;e2e;player;gpu;extensions" TIMEOUT 600 PROCESSORS 2)
        # An extension on the public facade in a running game: ctx.net.fetch
        # to a local HTTP server, stage-back and stage-front drawing among the
        # characters and moved by [camera], and a line filter's line in the
        # message and the backlog (scripts/test-extension-runtime-journey.mjs).
        add_test(NAME PrismatiX.Player.ExtensionRuntimeJourney
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-extension-runtime-journey.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --packager $<TARGET_FILE:PrismatiXPackager>
                    --player-qa $<TARGET_FILE:PrismatiXPlayerQA>)
        set_tests_properties(PrismatiX.Player.ExtensionRuntimeJourney PROPERTIES
            LABELS "native;e2e;player;extensions" TIMEOUT 300 PROCESSORS 2)
        # [depth] and [camera]: depth at rest changes nothing, five camera
        # states with depth of field, save, load, rollback, a move saved
        # halfway, reduced motion, auto and skip; 16:9 and 4:3
        # (scripts/test-camera-depth-journey.mjs).
        foreach(variant basic 4x3)
            add_test(NAME PrismatiX.Player.CameraDepthJourney.${variant}
                COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                        "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-camera-depth-journey.mjs"
                        --variant ${variant}
                        --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                        --packager $<TARGET_FILE:PrismatiXPackager>
                        --player-qa $<TARGET_FILE:PrismatiXPlayerQA>)
            set_tests_properties(PrismatiX.Player.CameraDepthJourney.${variant} PROPERTIES
                LABELS "native;e2e;player;stage" TIMEOUT 600 PROCESSORS 2)
        endforeach()
        # A project's own .pxperform validates, packs and plays; saved,
        # loaded and rolled back halfway it lands where playing through does
        # (scripts/test-perform-journey.mjs).
        add_test(NAME PrismatiX.Player.PerformJourney
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-perform-journey.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --packager $<TARGET_FILE:PrismatiXPackager>
                    --player-qa $<TARGET_FILE:PrismatiXPlayerQA>)
        set_tests_properties(PrismatiX.Player.PerformJourney PROPERTIES
            LABELS "native;e2e;player;stage" TIMEOUT 600 PROCESSORS 2)
        # A chapter card the Story pushes shows its [chapter] (as the first
        # command too) and closes with Dismiss and Escape
        # (scripts/test-chapter-card-journey.mjs).
        add_test(NAME PrismatiX.Player.ChapterCardJourney
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-chapter-card-journey.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --packager $<TARGET_FILE:PrismatiXPackager>
                    --player-qa $<TARGET_FILE:PrismatiXPlayerQA>)
        set_tests_properties(PrismatiX.Player.ChapterCardJourney PROPERTIES
            LABELS "native;e2e;player;ui" TIMEOUT 300 PROCESSORS 2)
        # [bg] and [bgm] re-expressed on the public facade alone leave the
        # game the built-ins leave: state and screen, saved, loaded and rolled
        # back (scripts/test-facade-builtins-journey.mjs).
        add_test(NAME PrismatiX.Player.FacadeBuiltinsJourney
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-facade-builtins-journey.mjs"
                    --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                    --packager $<TARGET_FILE:PrismatiXPackager>
                    --player-qa $<TARGET_FILE:PrismatiXPlayerQA>)
        set_tests_properties(PrismatiX.Player.FacadeBuiltinsJourney PROPERTIES
            LABELS "native;e2e;player;extensions" TIMEOUT 300 PROCESSORS 2)
        # packages/cli's overlay tests with this build's Packager and Player:
        # a signed overlay built straight from an artifact against a packed
        # distribution in the platform's default layout, then a chained one.
        # `pnpm test` skips the native test without these variables.
        add_test(NAME PrismatiX.CLI.NativeOverlay
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}" --test
                    "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/test/overlay-command.test.js")
        set_tests_properties(PrismatiX.CLI.NativeOverlay PROPERTIES
            ENVIRONMENT "PRISMATIX_NATIVE_PACKAGER=$<TARGET_FILE:PrismatiXPackager>;PRISMATIX_NATIVE_PLAYER=$<TARGET_FILE:PrismatiXPlayer>"
            LABELS "native;e2e;packager;overlay;cli" TIMEOUT 600 PROCESSORS 2)
        # The engine's test extension packed, published to a local registry
        # stand-in, added to another project, validated, built and played in
        # this build's PreviewHost (packages/cli/test/extension-roundtrip.test.ts).
        # The PreviewHost runs on SDL's dummy video driver and software
        # renderer, so this needs no display or GPU.
        add_test(NAME PrismatiX.CLI.ExtensionRoundTrip
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}" --test
                    "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/test/extension-roundtrip.test.js"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli")
        set_tests_properties(PrismatiX.CLI.ExtensionRoundTrip PROPERTIES
            ENVIRONMENT "PRISMATIX_NATIVE_PREVIEW_HOST=$<TARGET_FILE:PrismatiXPreviewHost>"
            LABELS "sdk;contract;extension;cli;preview" TIMEOUT 300)
        # The shell examples of docs/getting-started.md, cli.md,
        # extensions-sharing.md and shipping.md run against the CLI, with this
        # build's Packager, Player and PreviewHost for the lines that need them
        # (packages/cli/test/docs-examples.test.ts). Native tools run on SDL's
        # dummy video driver and software renderer; the Player is only packed,
        # never started.
        add_test(NAME PrismatiX.Docs.Examples
            COMMAND "${PRISMATIX_NODE_EXECUTABLE}" --test
                    "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/test/docs-examples.test.js"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli")
        set_tests_properties(PrismatiX.Docs.Examples PROPERTIES
            ENVIRONMENT "PRISMATIX_NATIVE_PACKAGER=$<TARGET_FILE:PrismatiXPackager>;PRISMATIX_NATIVE_PLAYER=$<TARGET_FILE:PrismatiXPlayer>;PRISMATIX_NATIVE_PREVIEW_HOST=$<TARGET_FILE:PrismatiXPreviewHost>"
            LABELS "docs;cli;contract;packager" TIMEOUT 900 PROCESSORS 2)
        if(WIN32)
            # A project more than 300 characters deep is validated, previewed,
            # played and packed, and a game whose data passes 260 characters
            # starts (scripts/test-windows-long-paths.mjs). Skipped (77) when
            # Windows' LongPathsEnabled is off.
            add_test(NAME PrismatiX.Windows.LongPaths
                COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                        "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/test-windows-long-paths.mjs"
                        --cli "${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js"
                        --packager $<TARGET_FILE:PrismatiXPackager>
                        --player $<TARGET_FILE:PrismatiXPlayer>
                        --player-qa $<TARGET_FILE:PrismatiXPlayerQA>
                        --preview-host $<TARGET_FILE:PrismatiXPreviewHost>)
            set_tests_properties(PrismatiX.Windows.LongPaths PROPERTIES
                LABELS "native;e2e;player;preview;packager;windows"
                TIMEOUT 600 PROCESSORS 2 SKIP_RETURN_CODE 77)
        endif()
    endif()
    prismatix_suite_add_test(PrismatiXPackagerTests
        ID PlayerCatalogNativeAcceptance
        SOURCE Tests/PlayerCatalogNativeAcceptanceTests.cpp
        NAME PrismatiX.Player.CatalogNativeAcceptance
        LABELS "native;e2e;player;characters"
        ARGS $<TARGET_FILE:PrismatiXPlayerQA>
             ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/MultiLocaleVN/Content
             ${CMAKE_CURRENT_SOURCE_DIR}/../Resources/Fonts/NotoSansTC-Bold.ttf
             ${CMAKE_CURRENT_SOURCE_DIR}/../Resources/Branding/PrismatiXEngine_Logo.png
             "${PRISMATIX_NODE_EXECUTABLE}"
             ${CMAKE_CURRENT_SOURCE_DIR}/../packages/cli/dist/src/cli.js
             ${CMAKE_CURRENT_SOURCE_DIR}/Tests/journeys/catalog.mjs)
    if(NOT PRISMATIX_NODE_EXECUTABLE)
        message(STATUS "Node.js not found; PrismatiX.Player.CatalogNativeAcceptance is disabled")
        set_tests_properties(PrismatiX.Player.CatalogNativeAcceptance
                             PROPERTIES DISABLED TRUE)
    endif()
    # The shipped Player must not even contain the QA hook names.
    add_test(
        NAME PrismatiX.Player.ShippedWithoutQaHooks
        COMMAND ${CMAKE_COMMAND}
                -DSHIPPED=$<TARGET_FILE:PrismatiXPlayer>
                -DQA=$<TARGET_FILE:PrismatiXPlayerQA>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/PlayerQaHooksGate.cmake)
    set_tests_properties(PrismatiX.Player.ShippedWithoutQaHooks
                         PROPERTIES LABELS "native;player;release")
    set_tests_properties(
        PrismatiX.Player.CatalogNativeAcceptance
        PROPERTIES
            RUN_SERIAL TRUE
            TIMEOUT 120)

    add_test(NAME PrismatiX.SDK.PackagerCliContract
        COMMAND ${CMAKE_COMMAND}
            -DPACKAGER=$<TARGET_FILE:PrismatiXPackager>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/PackagerCliContract.cmake)
    set_tests_properties(PrismatiX.SDK.PackagerCliContract
                         PROPERTIES LABELS "sdk;contract;packager")

    prismatix_suite_add_test(PrismatiXSdkContractTests
        ID UiContract SOURCE Tests/UiContractTests.cpp
        NAME PrismatiX.SDK.UiContract LABELS "sdk;contract;ui")

    prismatix_suite_add_test(PrismatiXContractTests
        ID UiRuntimeAdapter SOURCE Tests/UiRuntimeAdapterTests.cpp
        NAME PrismatiX.SDK.UiRuntimeAdapter LABELS "sdk;runtime;contract;ui")

    prismatix_suite_add_test(PrismatiXContractTests
        ID UiButtonState SOURCE Tests/UiButtonStateTests.cpp
        NAME PrismatiX.SDK.UiButtonState LABELS "sdk;runtime;contract;ui")

    prismatix_suite_add_test(PrismatiXContractTests
        ID UiStockHud SOURCE Tests/UiStockHudTests.cpp
        NAME PrismatiX.SDK.UiStockHud LABELS "sdk;runtime;contract;ui;stage")

    prismatix_suite_add_test(PrismatiXContractTests
        ID VirtualizedView SOURCE Tests/VirtualizedViewTests.cpp
        NAME PrismatiX.SDK.VirtualizedView LABELS "sdk;runtime;ui")

    prismatix_suite_add_test(PrismatiXContractTests
        ID UiTypeRegistry SOURCE Tests/UiTypeRegistryContractTests.cpp
        NAME PrismatiX.SDK.UiTypeRegistryContract
        LABELS "sdk;runtime;contract;ui")

    add_test(NAME PrismatiX.SDK.ReferenceContract
             COMMAND PrismatiXSDKReference --check
                     "${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/contract-manifest.json"
                     "${PRISMATIX_UI_TYPE_MANIFEST}"
                     "${PRISMATIX_SDK_REFERENCE}")
    set_tests_properties(PrismatiX.SDK.ReferenceContract
                         PROPERTIES LABELS "sdk;contract;documentation")

    prismatix_suite_add_test(PrismatiXContractTests
        ID SDKManifest SOURCE Tests/SDKManifestContractTests.cpp
        NAME PrismatiX.SDK.ManifestContract
        LABELS "sdk;contract;architecture"
        DEFINITIONS
            "PRISMATIX_RUNTIME_MANIFEST_PATH=\"${CMAKE_CURRENT_BINARY_DIR}/install/runtime-manifest.json\""
            "PRISMATIX_EXECUTABLE_SUFFIX=\"${CMAKE_EXECUTABLE_SUFFIX}\"")

    prismatix_suite_add_test(PrismatiXSdkContractTests
        ID RuntimeIrContract SOURCE Tests/RuntimeIrContractTests.cpp
        NAME PrismatiX.SDK.RuntimeIrContract LABELS "sdk;contract"
        DEFINITIONS
            "PRISMATIX_STORY_GOLDEN_IR_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/story-compiler-golden.pxir\"")

    # The binary Runtime IR and source map (format revision 2): goldens written
    # by the TypeScript encoder, round trips, revision refusal, corrupt input.
    prismatix_suite_add_test(PrismatiXSdkContractTests
        ID RuntimeIrBinary SOURCE Tests/RuntimeIrBinaryTests.cpp
        NAME PrismatiX.SDK.RuntimeIrBinary LABELS "sdk;contract"
        DEFINITIONS
            "PRISMATIX_STORY_GOLDEN_IR_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/story-compiler-golden.pxir\""
            "PRISMATIX_STORY_GOLDEN_MAP_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/story-compiler-golden.pxmap\""
            "PRISMATIX_STORY_GOLDEN_BINARY_IR_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/story-compiler-golden.binary.pxir\""
            "PRISMATIX_STORY_GOLDEN_BINARY_MAP_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/story-compiler-golden.binary.pxmap\""
            "PRISMATIX_MACRO_FRAMES_MAP_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/source-map-macro-frames.pxmap\""
            "PRISMATIX_MACRO_FRAMES_BINARY_MAP_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/source-map-macro-frames.binary.pxmap\"")

    prismatix_suite_add_test(PrismatiXContractTests
        ID RuntimeIrRuntimeAdapter SOURCE Tests/RuntimeIrRuntimeAdapterTests.cpp
        NAME PrismatiX.SDK.RuntimeIrRuntimeAdapter
        LABELS "sdk;runtime;contract"
        DEFINITIONS
            "PRISMATIX_RUNTIME_IR_SCHEMA_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/runtime-ir.schema.json\"")

    prismatix_suite_add_test(PrismatiXContractTests
        ID RuntimeIrPatch SOURCE Tests/RuntimeIrPatchTests.cpp
        NAME PrismatiX.Runtime.RuntimeIrPatch
        LABELS "runtime;contract;preview;patch")

    prismatix_suite_add_test(PrismatiXContractTests
        ID StorySyntax SOURCE Tests/StorySyntaxRuntimeTests.cpp
        NAME PrismatiX.Runtime.StorySyntax
        LABELS "runtime;contract;narrative")

    # The Story debugger against its protocol fixture (the authoring SDK's
    # story-debug-protocol tests read the same file).
    prismatix_suite_add_test(PrismatiXContractTests
        ID StoryDebugger SOURCE Tests/StoryDebuggerTests.cpp
        NAME PrismatiX.Runtime.StoryDebugger
        LABELS "runtime;contract;debugger;preview"
        DEFINITIONS
            "PRISMATIX_STORY_DEBUG_IR_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/story-debug.pxir\""
            "PRISMATIX_STORY_DEBUG_MAP_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/story-debug.pxmap\""
            "PRISMATIX_STORY_DEBUG_PROTOCOL_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/story-debug-protocol.json\"")

    prismatix_suite_add_test(PrismatiXContractTests
        ID StoryLanguage SOURCE Tests/StoryLanguageRuntimeTests.cpp
        NAME PrismatiX.Runtime.StoryLanguage
        LABELS "runtime;contract;narrative;save;rollback"
        DEFINITIONS
            "PRISMATIX_STORY_LANGUAGE_GOLDEN_IR_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/story-language-golden.pxir\""
            "PRISMATIX_STORY_LANGUAGE_GOLDEN_EDITED_IR_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/story-language-golden-edited.pxir\"")

    prismatix_suite_add_test(PrismatiXContractTests
        ID RollbackProperty SOURCE Tests/RollbackPropertyTests.cpp
        NAME PrismatiX.Runtime.RollbackProperty
        LABELS "runtime;contract;save;rollback"
        DEFINITIONS
            "PRISMATIX_ROLLBACK_PROPERTY_IR_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../Contracts/fixtures/rollback-property.pxir\"")

    prismatix_suite_add_test(PrismatiXContractTests
        ID SaveResumeUpdate SOURCE Tests/SaveResumeUpdateTests.cpp
        NAME PrismatiX.Runtime.SaveResumeUpdate
        LABELS "runtime;contract;narrative;save")

    prismatix_suite_add_test(PrismatiXContractTests
        ID AssetResolver SOURCE Tests/RuntimeAssetResolverTests.cpp
        NAME PrismatiX.Runtime.AssetResolver
        LABELS "runtime;contract;narrative;resource")

    add_test(NAME PrismatiX.SDK.PreviewHostProtocol
        COMMAND ${CMAKE_COMMAND}
            -DPREVIEW_HOST=$<TARGET_FILE:PrismatiXPreviewHost>
            -DINPUT_FILE=${CMAKE_CURRENT_SOURCE_DIR}/Tests/PreviewHostInput.ndjson
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/PreviewHostSmoke.cmake)
    set_tests_properties(PrismatiX.SDK.PreviewHostProtocol
                         PROPERTIES LABELS "sdk;contract;preview")
    add_test(NAME PrismatiX.SDK.PreviewHostScriptDebug
        COMMAND ${CMAKE_COMMAND}
            -DPREVIEW_HOST=$<TARGET_FILE:PrismatiXPreviewHost>
            -DFIXTURE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/PreviewHostScript
            -DINPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/PreviewHostScriptDebugInput.ndjson
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/PreviewHostScriptDebug.cmake)
    set_tests_properties(PrismatiX.SDK.PreviewHostScriptDebug
                         PROPERTIES LABELS "sdk;contract;preview;script;javascript;debugger")
    add_test(NAME PrismatiX.SDK.PreviewHostScriptAction
        COMMAND ${CMAKE_COMMAND}
            -DPREVIEW_HOST=$<TARGET_FILE:PrismatiXPreviewHost>
            -DFIXTURE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/PreviewHostScript
            -DINPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/PreviewHostScriptActionInput.ndjson
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/PreviewHostScriptAction.cmake)
    set_tests_properties(PrismatiX.SDK.PreviewHostScriptAction
                         PROPERTIES LABELS "sdk;contract;preview;script;javascript;action")
    add_test(NAME PrismatiX.SDK.PreviewHostRuntimeAssets
        COMMAND ${CMAKE_COMMAND}
            -DPREVIEW_HOST=$<TARGET_FILE:PrismatiXPreviewHost>
            -DFIXTURE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/PreviewHostScript
            -DINPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/PreviewHostRuntimeAssetsInput.ndjson
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/PreviewHostRuntimeAssets.cmake)
    set_tests_properties(PrismatiX.SDK.PreviewHostRuntimeAssets
                         PROPERTIES LABELS "sdk;contract;preview;narrative;resource")
    add_test(NAME PrismatiX.SDK.PreviewHostResolution
        COMMAND ${CMAKE_COMMAND}
            -DPREVIEW_HOST=$<TARGET_FILE:PrismatiXPreviewHost>
            -DFIXTURE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/PreviewHostScript
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/PreviewHostResolution
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/PreviewHostResolution.cmake)
    set_tests_properties(PrismatiX.SDK.PreviewHostResolution
                         PROPERTIES LABELS "sdk;contract;preview")
    add_test(NAME PrismatiX.SDK.PreviewHostSavePages
        COMMAND ${CMAKE_COMMAND}
            -DPREVIEW_HOST=$<TARGET_FILE:PrismatiXPreviewHost>
            -DFIXTURE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/PreviewHostScript
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/PreviewHostSavePages
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/PreviewHostSavePages.cmake)
    set_tests_properties(PrismatiX.SDK.PreviewHostSavePages
                         PROPERTIES LABELS "sdk;contract;preview")
    add_test(NAME PrismatiX.SDK.PreviewHostScreenValues
        COMMAND ${CMAKE_COMMAND}
            -DPREVIEW_HOST=$<TARGET_FILE:PrismatiXPreviewHost>
            -DFIXTURE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/PreviewHostScript
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/PreviewHostScreenValues
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/PreviewHostScreenValues.cmake)
    set_tests_properties(PrismatiX.SDK.PreviewHostScreenValues
                         PROPERTIES LABELS "sdk;contract;preview")
    add_test(NAME PrismatiX.SDK.PreviewHostStorySeek
        COMMAND ${CMAKE_COMMAND}
            -DPREVIEW_HOST=$<TARGET_FILE:PrismatiXPreviewHost>
            -DFIXTURE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/PreviewHostScript
            -DINPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/PreviewHostStorySeekInput.ndjson
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/PreviewHostStorySeek.cmake)
    set_tests_properties(PrismatiX.SDK.PreviewHostStorySeek
                         PROPERTIES LABELS "sdk;contract;preview;narrative")

    # A test program of its own, for the few that must stay one (see above).
    function(prismatix_add_simple_test target source test_name labels link_target)
        add_executable(${target} ${source})
        target_link_libraries(${target} PRIVATE ${link_target})
        prismatix_configure_target(${target})
        prismatix_use_pch(${target} PrismatiXTestPch)
        add_test(NAME ${test_name} COMMAND ${target})
        set_tests_properties(${test_name} PROPERTIES LABELS "${labels}")
    endfunction()

    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID SaveLoad SOURCE Tests/Integration/SaveLoadIntegrationTests.cpp
        NAME PrismatiX.Integration.Runtime.SaveLoad LABELS "integration;runtime;save")
    # Saves, settings and profiles of every released format revision
    # (Tests/Data/SaveCompat/formats.json) load, migrate and continue; a
    # format change without a new revision, its golden files and a migration
    # fails here.
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID SaveFormatCompatibility SOURCE Tests/Integration/SaveFormatCompatibilityTests.cpp
        NAME PrismatiX.Integration.Runtime.SaveFormatCompatibility
        LABELS "integration;runtime;save;compatibility;contract"
        DEFINITIONS PRISMATIX_SAVE_COMPAT_DATA="${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data/SaveCompat")
    # A save of one release loads on the next whatever the update changed in
    # the Story: stable line IDs, else the nearest earlier label.
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID CrossReleaseSave SOURCE Tests/Integration/CrossReleaseSaveTests.cpp
        NAME PrismatiX.Integration.Runtime.CrossReleaseSave
        LABELS "integration;runtime;save;compatibility")
    prismatix_add_simple_test(
        PrismatiXVmRegistryTests
        Tests/VmRegistryTests.cpp
        PrismatiX.Integration.Runtime.VmRegistry
        "integration;runtime;vm;save;rollback;seek;contract" PrismatiXRuntime)
    target_compile_definitions(PrismatiXVmRegistryTests PRIVATE
        PRISMATIX_ENGINE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
        PRISMATIX_REPOSITORY_DIR="${CMAKE_CURRENT_SOURCE_DIR}/..")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID DialogueScenario SOURCE Tests/Integration/DialogueScenarioIntegrationTests.cpp
        NAME PrismatiX.Integration.Runtime.DialogueScenario LABELS "integration;runtime;dialogue;scenario")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID BacklogStableIdentity SOURCE Tests/BacklogStableIdentityTests.cpp
        NAME PrismatiX.Integration.Player.BacklogStableIdentity LABELS "integration;player;runtime;backlog;rollback;accessibility")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID Behavior SOURCE Tests/Integration/BehaviorIntegrationTests.cpp
        NAME PrismatiX.Integration.Runtime.Behavior LABELS "integration;runtime;behavior")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID JavaScriptHost SOURCE Tests/Integration/JavaScriptHostIntegrationTests.cpp
        NAME PrismatiX.Integration.Runtime.JavaScriptHost LABELS "integration;runtime;script;javascript")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID ScriptFlow SOURCE Tests/Integration/ScriptFlowIntegrationTests.cpp
        NAME PrismatiX.Integration.Runtime.ScriptFlow LABELS "integration;runtime;script;javascript;save;rollback")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID ScriptScreenData SOURCE Tests/Integration/ScriptScreenDataTests.cpp
        NAME PrismatiX.Integration.Runtime.ScriptScreenData LABELS "integration;runtime;script;ui")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID ScriptGlobalData SOURCE Tests/Integration/ScriptGlobalDataTests.cpp
        NAME PrismatiX.Integration.Runtime.ScriptGlobalData LABELS "integration;runtime;script;persistence")
    # ctx.net.fetch: declared origins, journaled answers, the platform client.
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID ScriptNet SOURCE Tests/Integration/ScriptNetTests.cpp
        NAME PrismatiX.Integration.Runtime.ScriptNet LABELS "integration;runtime;script;extensions")
    # Engine.FilterLines: extensions' line filters in load order.
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID ScriptLineFilter SOURCE Tests/Integration/ScriptLineFilterTests.cpp
        NAME PrismatiX.Integration.Runtime.ScriptLineFilter LABELS "integration;runtime;script;extensions")
    # A native extension library (layer 2) the test signs and loads.
    add_library(PrismatiXTestNativePlugin SHARED
        Tests/Fixtures/NativePlugin/TestNativePlugin.c)
    target_include_directories(PrismatiXTestNativePlugin PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    set_target_properties(PrismatiXTestNativePlugin PROPERTIES
        C_VISIBILITY_PRESET hidden PREFIX "")
    add_dependencies(PrismatiXIntegrationTests PrismatiXTestNativePlugin)
    set_property(SOURCE Tests/Integration/JavaScriptHostIntegrationTests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        PRISMATIX_TEST_NATIVE_PLUGIN="$<TARGET_FILE:PrismatiXTestNativePlugin>")
    # Layer 2 hands sound to a bus (ABI 1.2 play_audio).
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID NativeAudio SOURCE Tests/Integration/NativeAudioTests.cpp
        NAME PrismatiX.Integration.Runtime.NativeAudio LABELS "integration;runtime;native;audio;extensions")
    set_property(SOURCE Tests/Integration/NativeAudioTests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        PRISMATIX_TEST_NATIVE_PLUGIN="$<TARGET_FILE:PrismatiXTestNativePlugin>")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID Animation SOURCE Tests/Integration/AnimationIntegrationTests.cpp
        NAME PrismatiX.Integration.Runtime.Animation LABELS "integration;runtime;animation")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID RuntimeResource SOURCE Tests/Integration/RuntimeResourceIntegrationTests.cpp
        NAME PrismatiX.Integration.Runtime.Resources LABELS "integration;runtime;resource")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID VideoPlayer SOURCE Tests/Integration/VideoPlayerAcceptanceTests.cpp
        NAME PrismatiX.Acceptance.Runtime.Video LABELS "acceptance;runtime;video;ffmpeg;native")
    set_property(SOURCE Tests/Integration/VideoPlayerAcceptanceTests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        PRISMATIX_VIDEO_FIXTURE_BASE64="${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/Video/h264-aac.mp4.b64")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID Graphics SOURCE Tests/Integration/GraphicsIntegrationTests.cpp
        NAME PrismatiX.Integration.Runtime.Graphics LABELS "integration;runtime;graphics;gpu;native")
    # A node .pxeffect compiled offline the way the Packager compiles one, so
    # the raw drawing pixel test runs a real custom effect.
    set(PRISMATIX_TEST_EFFECT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/test-effects")
    set(PRISMATIX_TEST_EFFECT_SOURCE
        "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/Effects/raw-rotate.frag.hlsl")
    if(APPLE OR NOT PRISMATIX_SHADERCROSS_DXIL)
        add_custom_command(
            OUTPUT "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.spv" "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.msl"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${PRISMATIX_TEST_EFFECT_DIR}"
            COMMAND "${PRISMATIX_SHADERCROSS_EXECUTABLE}" "${PRISMATIX_TEST_EFFECT_SOURCE}"
                    --source HLSL --dest SPIRV --stage fragment
                    --entrypoint main --output "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.spv"
            COMMAND "${PRISMATIX_SHADERCROSS_EXECUTABLE}" "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.spv"
                    --source SPIRV --dest MSL --stage fragment
                    --entrypoint main --output "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.msl"
            DEPENDS "${PRISMATIX_TEST_EFFECT_SOURCE}"
            COMMENT "Offline-compiling the raw drawing test effect"
            VERBATIM)
        set(PRISMATIX_TEST_EFFECT_ARTIFACTS
            "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.spv" "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.msl")
    else()
        add_custom_command(
            OUTPUT "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.spv" "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.dxil"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${PRISMATIX_TEST_EFFECT_DIR}"
            COMMAND "${PRISMATIX_SHADERCROSS_EXECUTABLE}" "${PRISMATIX_TEST_EFFECT_SOURCE}"
                    --source HLSL --dest SPIRV --stage fragment
                    --entrypoint main --output "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.spv"
            COMMAND "${PRISMATIX_SHADERCROSS_EXECUTABLE}" "${PRISMATIX_TEST_EFFECT_SOURCE}"
                    --source HLSL --dest DXIL --stage fragment
                    --entrypoint main --output "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.dxil"
            DEPENDS "${PRISMATIX_TEST_EFFECT_SOURCE}"
            COMMENT "Offline-compiling the raw drawing test effect"
            VERBATIM)
        set(PRISMATIX_TEST_EFFECT_ARTIFACTS
            "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.spv" "${PRISMATIX_TEST_EFFECT_DIR}/raw-rotate.dxil")
    endif()
    add_custom_target(PrismatiXTestEffects DEPENDS ${PRISMATIX_TEST_EFFECT_ARTIFACTS})
    add_dependencies(PrismatiXIntegrationTests PrismatiXTestEffects)
    set_property(SOURCE Tests/Integration/GraphicsIntegrationTests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        PRISMATIX_RESOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../Resources"
        PRISMATIX_TEST_EFFECT_DIR="${PRISMATIX_TEST_EFFECT_DIR}")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID StageGraphParticle SOURCE Tests/Integration/StageGraphParticleIntegrationTests.cpp
        NAME PrismatiX.Integration.Runtime.StageGraphParticles LABELS "integration;runtime;graphics;stage;particles;save")
    set_property(SOURCE Tests/Integration/StageGraphParticleIntegrationTests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        PRISMATIX_RESOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../Resources")
    # Glyph atlas text against per-string textures on the software renderer
    # (headless: no gpu or graphics label).
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID GlyphAtlasText SOURCE Tests/Integration/GlyphAtlasTextTests.cpp
        NAME PrismatiX.Integration.Text.GlyphAtlas LABELS "integration;runtime;text;atlas")
    set_property(SOURCE Tests/Integration/GlyphAtlasTextTests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        PRISMATIX_RESOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../Resources")
    # Text that fits its box (minFontSize, textOverflow, maxLines), headless.
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID TextFit SOURCE Tests/Integration/TextFitTests.cpp
        NAME PrismatiX.Integration.Text.Fit LABELS "integration;runtime;text;ui")
    set_property(SOURCE Tests/Integration/TextFitTests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        PRISMATIX_RESOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../Resources")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID AssetPreload SOURCE Tests/Integration/AssetPreloadIntegrationTests.cpp
        NAME PrismatiX.Integration.Runtime.AssetPreload LABELS "integration;runtime;graphics;asset;native")
    # The adapter the GPU tests draw on, checked against the one CI pins
    # (.github/actions/native-tests: lavapipe, WARP or the VM's Metal).
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID GpuAdapterProbe SOURCE Tests/Integration/GpuAdapterProbeTests.cpp
        NAME PrismatiX.Integration.Graphics.AdapterProbe LABELS "integration;graphics;gpu;native;adapter")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID Accessibility SOURCE Tests/Integration/AccessibilityIntegrationTests.cpp
        NAME PrismatiX.Integration.Runtime.Accessibility LABELS "integration;runtime;ui;accessibility")
    if(WIN32)
        set(PRISMATIX_PLATFORM_ACCESSIBILITY_TEST
            PrismatiX.Integration.Runtime.Accessibility.WindowsUIA)
        set(PRISMATIX_PLATFORM_ACCESSIBILITY_LABELS
            "integration;runtime;ui;accessibility;native;window;windows")
    elseif(APPLE)
        set(PRISMATIX_PLATFORM_ACCESSIBILITY_TEST
            PrismatiX.Integration.Runtime.Accessibility.NSAccessibility)
        set(PRISMATIX_PLATFORM_ACCESSIBILITY_LABELS
            "integration;runtime;ui;accessibility;native;window;macos")
    else()
        set(PRISMATIX_PLATFORM_ACCESSIBILITY_TEST
            PrismatiX.Integration.Runtime.Accessibility.ATSPI)
        set(PRISMATIX_PLATFORM_ACCESSIBILITY_LABELS
            "integration;runtime;ui;accessibility;native;window;linux")
    endif()
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID PlatformAccessibility SOURCE Tests/Integration/PlatformAccessibilityIntegrationTests.cpp
        NAME "${PRISMATIX_PLATFORM_ACCESSIBILITY_TEST}" LABELS "${PRISMATIX_PLATFORM_ACCESSIBILITY_LABELS}")

    prismatix_suite_add_test(PrismatiXContractTests
        ID Style SOURCE Tests/Contract/StyleContractTests.cpp
        NAME PrismatiX.Contract.UI.Style LABELS "contract;runtime")
    prismatix_suite_add_test(PrismatiXContractTests
        ID Action SOURCE Tests/Contract/ActionContractTests.cpp
        NAME PrismatiX.Contract.UI.Action LABELS "contract;runtime")
    prismatix_suite_add_test(PrismatiXContractTests
        ID Animation SOURCE Tests/Contract/AnimationContractTests.cpp
        NAME PrismatiX.Contract.UI.Animation LABELS "contract;runtime")
    prismatix_suite_add_test(PrismatiXContractTests
        ID Splash SOURCE Tests/Contract/SplashContractTests.cpp
        NAME PrismatiX.Contract.Runtime.Splash LABELS "contract;runtime;splash")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID SplashSequencePlayer SOURCE Tests/Unit/Runtime/SplashSequencePlayerTests.cpp
        NAME PrismatiX.Unit.Runtime.Splash LABELS "unit;runtime;splash")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID UiBehaviorAuthoring SOURCE Tests/Unit/Runtime/UiBehaviorAuthoringTests.cpp
        NAME PrismatiX.Unit.Runtime.UiBehaviorAuthoring LABELS "unit;runtime;ui;behavior;animation"
        DEFINITIONS PRISMATIX_UI_BEHAVIOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/UiBehavior")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID FileSource SOURCE Tests/Unit/IO/FileSourceTests.cpp
        NAME PrismatiX.Unit.IO.FileSource LABELS "unit;io;archive;android")
    # Atomic, flushed replacement and the previous generation every
    # persistence file keeps (Engine/IO/AtomicFile.h, Engine/Progression/Persist.h).
    prismatix_suite_add_test(PrismatiXUnitTests
        ID AtomicFile SOURCE Tests/Unit/IO/AtomicFileTests.cpp
        NAME PrismatiX.Unit.IO.AtomicFile LABELS "unit;io;save")
    # A crashing child process leaves a crash report (Engine/Platform/CrashHandler.h).
    prismatix_suite_add_test(PrismatiXUnitTests
        ID CrashHandler SOURCE Tests/Unit/Platform/CrashHandlerTests.cpp
        NAME PrismatiX.Unit.Platform.CrashHandler LABELS "unit;platform;player")
    if(PRISMATIX_MEDIA_ENCODERS_FOUND)
        prismatix_suite_add_test(PrismatiXUnitTests
            ID MediaTranscoder SOURCE Tests/Unit/Packager/MediaTranscoderTests.cpp
            NAME PrismatiX.Unit.Packager.MediaTranscoder LABELS "unit;packager;media")
        target_link_libraries(PrismatiXUnitTests PRIVATE PrismatiXMediaTranscoder)
    endif()
    prismatix_suite_add_test(PrismatiXUnitTests
        ID AppLifecycle SOURCE Tests/Unit/Platform/AppLifecycleTests.cpp
        NAME PrismatiX.Unit.Platform.AppLifecycle LABELS "unit;platform;lifecycle;audio;android")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID ProcessWatch SOURCE Tests/Unit/Platform/ProcessWatchTests.cpp
        NAME PrismatiX.Unit.Platform.ProcessWatch LABELS "unit;platform;preview;player")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID TouchGesture SOURCE Tests/Unit/Platform/TouchGestureTests.cpp
        NAME PrismatiX.Unit.Platform.TouchGestures LABELS "unit;platform;input;touch;android")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID ProfileRules SOURCE Tests/Unit/Runtime/ProfileRulesTests.cpp
        NAME PrismatiX.Unit.Runtime.ProfileRules LABELS "unit;runtime;settings")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID StagePlacement SOURCE Tests/Unit/Runtime/StagePlacementTests.cpp
        NAME PrismatiX.Unit.Runtime.StagePlacement LABELS "unit;runtime;stage;save")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID StageDirection SOURCE Tests/Unit/Runtime/StageDirectionTests.cpp
        NAME PrismatiX.Unit.Runtime.StageDirection LABELS "unit;runtime;stage;save;rollback")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID StageDressing SOURCE Tests/Unit/Runtime/StageDressingTests.cpp
        NAME PrismatiX.Unit.Runtime.StageDressing LABELS "unit;runtime;stage;particles;save;rollback")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID StageCamera SOURCE Tests/Unit/Runtime/StageCameraTests.cpp
        NAME PrismatiX.Unit.Runtime.StageCamera LABELS "unit;runtime;stage;camera;save;rollback")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID MusicLoop SOURCE Tests/Unit/Audio/MusicLoopTests.cpp
        NAME PrismatiX.Unit.Audio.MusicLoop LABELS "unit;audio;save")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID PlayerNavigation SOURCE Tests/Unit/Runtime/PlayerNavigationTests.cpp
        NAME PrismatiX.Unit.Player.Navigation LABELS "unit;player;settings")
    # Export logs: the report, its privacy and the once-only crash offer.
    prismatix_suite_add_test(PrismatiXUnitTests
        ID LogExport SOURCE Tests/Unit/Runtime/LogExportTests.cpp
        NAME PrismatiX.Unit.Platform.LogExport LABELS "unit;player;privacy")
    # Story variables as screen data (vars.<name>) and player.variableNotices.
    prismatix_suite_add_test(PrismatiXUnitTests
        ID StoryVariableData SOURCE Tests/Unit/Runtime/StoryVariableDataTests.cpp
        NAME PrismatiX.Unit.UI.StoryVariableData LABELS "unit;ui;player")
    # Text templates ("日期：{日期}") and number formats on screens.
    prismatix_suite_add_test(PrismatiXUnitTests
        ID TextTemplate SOURCE Tests/Unit/Runtime/TextTemplateTests.cpp
        NAME PrismatiX.Unit.UI.TextTemplate LABELS "unit;ui;localization")
    # Text tags that move or fade glyphs ([wave], an extension's textTags).
    prismatix_suite_add_test(PrismatiXUnitTests
        ID GlyphEffects SOURCE Tests/Unit/Runtime/GlyphEffectsTests.cpp
        NAME PrismatiX.Unit.Text.GlyphEffects LABELS "unit;text;extension")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID PlayerBuiltinText SOURCE Tests/Unit/Runtime/PlayerBuiltinTextTests.cpp
        NAME PrismatiX.Unit.Player.BuiltinText LABELS "unit;player;localization")
    # The development session of `prismatix run --dev` (Applications/Player/
    # DevSession.h): opens only for a development package, refuses requests
    # without its secret.
    prismatix_suite_add_test(PrismatiXUnitTests
        ID PlayerDevSession SOURCE Tests/Unit/Runtime/PlayerDevSessionTests.cpp
        NAME PrismatiX.Unit.Player.DevSession LABELS "unit;player;security")
    target_sources(PrismatiXUnitTests PRIVATE
        Applications/Player/DevSession.cpp Applications/Player/LoopbackServer.cpp)
    if(WIN32)
        target_link_libraries(PrismatiXUnitTests PRIVATE ws2_32)
    endif()
    prismatix_suite_add_test(PrismatiXUnitTests
        ID JobSystem SOURCE Tests/Unit/Core/JobSystemTests.cpp
        NAME PrismatiX.Unit.Core.JobSystem LABELS "unit;core;jobs;threads")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID FramePacer SOURCE Tests/Unit/Platform/FramePacerTests.cpp
        NAME PrismatiX.Unit.Platform.FramePacer LABELS "unit;platform;player;performance")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID TextTextureCache SOURCE Tests/Unit/Graphics/TextTextureCacheTests.cpp
        NAME PrismatiX.Unit.Graphics.TextTextureCache LABELS "unit;graphics;text")
    prismatix_suite_add_test(PrismatiXUnitTests
        ID RuleMaskCache SOURCE Tests/Unit/Graphics/RuleMaskCacheTests.cpp
        NAME PrismatiX.Unit.Graphics.RuleMaskCache LABELS "unit;transition")
    prismatix_suite_add_test(PrismatiXIntegrationTests
        ID PlayerBootSplash SOURCE Tests/Integration/PlayerBootSplashIntegrationTests.cpp
        NAME PrismatiX.Integration.Player.BootSplash LABELS "integration;runtime;splash")

    if(PRISMATIX_PERFORMANCE_TESTS)
        prismatix_add_simple_test(
            PrismatiXPreviewPerformanceBudgetTests
            Tests/PreviewPerformanceBudgetTests.cpp
            PrismatiX.Performance.PreviewBudgets
            "performance;preview;runtime;budget" PrismatiXRuntimeCore)
        set_tests_properties(PrismatiX.Performance.PreviewBudgets
                             PROPERTIES TIMEOUT 60)
        # Prints VM instructions/second, 100k-line load time and memory and
        # seek time; see the file header for why it has no budgets.
        prismatix_add_simple_test(
            PrismatiXVmDispatchBenchmark
            Tests/VmDispatchBenchmark.cpp
            PrismatiX.Performance.VmDispatch
            "performance;vm;runtime" PrismatiXRuntime)
        set_tests_properties(PrismatiX.Performance.VmDispatch
                             PROPERTIES TIMEOUT 300)
    endif()

    # Times a compiled game's Runtime IR and source map load without a window
    # (run by hand on a `prismatix build --artifact-only` output; no test).
    add_executable(PrismatiXRuntimeIrLoadBenchmark Tests/RuntimeIrLoadBenchmark.cpp)
    target_link_libraries(PrismatiXRuntimeIrLoadBenchmark PRIVATE PrismatiXRuntime)
    prismatix_configure_target(PrismatiXRuntimeIrLoadBenchmark)
    prismatix_use_pch(PrismatiXRuntimeIrLoadBenchmark PrismatiXTestPch)

    add_executable(PrismatiXSoakTests Tests/SoakTests.cpp)
    target_link_libraries(PrismatiXSoakTests PRIVATE PrismatiXRuntime)
    prismatix_configure_target(PrismatiXSoakTests)
    prismatix_use_pch(PrismatiXSoakTests PrismatiXTestPch)
    if(PRISMATIX_STRESS_TESTS)
        add_test(NAME PrismatiX.Stress.Soak COMMAND PrismatiXSoakTests)
        set_tests_properties(PrismatiX.Stress.Soak PROPERTIES
                             LABELS "stress;performance;assets;timeline"
                             TIMEOUT 120)
    endif()

    add_executable(PrismatiXCommercialMegaVNTortureTests
                   Tests/CommercialMegaVNTortureTests.cpp)
    target_link_libraries(PrismatiXCommercialMegaVNTortureTests PRIVATE
                          PrismatiXRuntime PrismatiXPackagerSDK)
    prismatix_configure_target(PrismatiXCommercialMegaVNTortureTests)
    prismatix_use_pch(PrismatiXCommercialMegaVNTortureTests PrismatiXTestPch)
    if(PRISMATIX_STRESS_TESTS)
        add_test(NAME PrismatiX.Stress.CommercialMegaVN
                 COMMAND PrismatiXCommercialMegaVNTortureTests)
        set_tests_properties(PrismatiX.Stress.CommercialMegaVN PROPERTIES
                             LABELS "stress;commercial;packager;runtime;save;rollback;locale;soak"
                             TIMEOUT 180)
    endif()
    if(PRISMATIX_HEAVY_STRESS_TESTS)
        add_test(NAME PrismatiX.Stress.CommercialMegaVN.Heavy
                 COMMAND PrismatiXCommercialMegaVNTortureTests --heavy)
        # Its 15,000-file fixture takes under a minute to write on an SSD but
        # up to 15 minutes on a busy hard disk (TEMP); the pipeline budget
        # inside the test excludes it, and this bound only catches a hang.
        set_tests_properties(PrismatiX.Stress.CommercialMegaVN.Heavy PROPERTIES
                             LABELS "stress;heavy;commercial;packager;runtime;save;rollback;locale;soak"
                             TIMEOUT 1800)
    endif()

    # The stress programs and the load benchmark link the whole Runtime; a
    # default build makes them only when their tests are on (the weekly job
    # builds them by name), so an edit to the Runtime relinks three
    # executables fewer. `cmake --build <dir> --target <name>` makes any of them.
    if(NOT PRISMATIX_STRESS_TESTS AND NOT PRISMATIX_HEAVY_STRESS_TESTS)
        set_target_properties(PrismatiXSoakTests PrismatiXCommercialMegaVNTortureTests
                              PROPERTIES EXCLUDE_FROM_ALL ON)
    endif()
    if(NOT PRISMATIX_PERFORMANCE_TESTS)
        set_target_properties(PrismatiXRuntimeIrLoadBenchmark PROPERTIES EXCLUDE_FROM_ALL ON)
    endif()

    # Every test program of the suites is registered; write each suite's main
    # and give the suite executables the test precompiled header.
    foreach(_suite IN ITEMS PrismatiXUnitTests PrismatiXContractTests
            PrismatiXSdkContractTests PrismatiXPreviewContractTests
            PrismatiXIntegrationTests PrismatiXPackagerTests)
        prismatix_finish_test_suite(${_suite})
        prismatix_use_pch(${_suite} PrismatiXTestPch)
    endforeach()

    add_test(NAME PrismatiX.Architecture.SDK
             COMMAND ${CMAKE_COMMAND}
                     -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/SDKArchitectureGate.cmake)
    set_tests_properties(PrismatiX.Architecture.SDK PROPERTIES
                         LABELS "architecture;sdk")
    # Line length and file size budgets of the C++ sources
    # (scripts/check-source-layout.mjs, scripts/source-layout-allowlist.json).
    if(PRISMATIX_NODE_EXECUTABLE)
        add_test(NAME PrismatiX.Architecture.SourceLayout
                 COMMAND "${PRISMATIX_NODE_EXECUTABLE}"
                         "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/check-source-layout.mjs")
        set_tests_properties(PrismatiX.Architecture.SourceLayout PROPERTIES
                             LABELS "architecture")
    endif()

    # A crashed assertion can open a native debug dialog on Windows and leave
    # the process alive forever. Every registered release-gate test therefore
    # has an explicit upper bound; long stress coverage gets its own budget.
    # A test that declared its own bound above keeps it.
    get_property(PRISMATIX_REGISTERED_TESTS DIRECTORY PROPERTY TESTS)
    foreach(PRISMATIX_TEST IN LISTS PRISMATIX_REGISTERED_TESTS)
        get_test_property(${PRISMATIX_TEST} TIMEOUT PRISMATIX_TEST_TIMEOUT)
        if(NOT PRISMATIX_TEST_TIMEOUT)
            set_tests_properties(${PRISMATIX_TEST} PROPERTIES TIMEOUT 60)
        endif()
    endforeach()

    # Every test without a gpu, graphics, video or window label runs headless: SDL's
    # dummy video and audio drivers, the software renderer and no SDL_GPU
    # device, for the test and every PreviewHost, Player or QA Player it
    # starts. No window opens and no GPU is touched, so the regular set runs
    # on a machine whose GPU is busy or absent. PRISMATIX_TEST_HEADLESS tells
    # a test to skip the few checks that need a GPU (their gpu-labelled entry
    # runs them). A window label marks a test that needs a real OS window but
    # no GPU, such as the platform accessibility bridges. Configure with
    # -DPRISMATIX_TEST_HEADLESS=OFF to run the whole set on the machine's real
    # video driver instead.
    option(PRISMATIX_TEST_HEADLESS "Run tests without gpu/graphics/video/window labels headless" ON)
    if(PRISMATIX_TEST_HEADLESS)
        foreach(PRISMATIX_TEST IN LISTS PRISMATIX_REGISTERED_TESTS)
            get_test_property(${PRISMATIX_TEST} LABELS PRISMATIX_TEST_LABELS)
            if(NOT PRISMATIX_TEST_LABELS MATCHES "(^|;)(gpu|graphics|video|window)(;|$)")
                set_property(TEST ${PRISMATIX_TEST} APPEND PROPERTY ENVIRONMENT
                    "SDL_VIDEO_DRIVER=dummy" "SDL_RENDER_DRIVER=software"
                    "SDL_AUDIO_DRIVER=dummy" "SDL_GPU_DRIVER=none"
                    "PRISMATIX_TEST_HEADLESS=1")
            endif()
        endforeach()
    endif()
    # The packaged-Player journey packs six distributions and launches the
    # Player eight times: about three minutes on a Windows release build, more
    # under sanitizers or a parallel run. Its waits end as soon as each step
    # is logged, so this bound only limits how long a hung run takes to fail.
    set_tests_properties(PrismatiX.Player.CatalogNativeAcceptance
                         PROPERTIES TIMEOUT 1200)
    # The weekly RSS gate streams a real multi-GiB media entry. Regular runs
    # use 32 MiB through the identical path; only input size changes.
    set_tests_properties(PrismatiX.SDK.PackagerContract PROPERTIES TIMEOUT 600)
    if(PRISMATIX_STRESS_TESTS)
        set_tests_properties(PrismatiX.Stress.Soak PROPERTIES TIMEOUT 120)
        set_tests_properties(PrismatiX.Stress.CommercialMegaVN PROPERTIES TIMEOUT 180)
    endif()
    if(PRISMATIX_HEAVY_STRESS_TESTS)
        set_tests_properties(PrismatiX.Stress.CommercialMegaVN.Heavy
                             PROPERTIES TIMEOUT 1800)
    endif()

    add_custom_target(PrismatiXSDKTests DEPENDS
        PrismatiXPackager
        PrismatiXUiTypeRegistryManifest
        PrismatiXInputKeyRegistryManifest
        PrismatiXSDKReferenceDocument
        PrismatiXUnitTests
        PrismatiXContractTests
        PrismatiXSdkContractTests
        PrismatiXPreviewContractTests
        PrismatiXIntegrationTests
        PrismatiXPackagerTests
        PrismatiXPreviewHost
        PrismatiXPlayer
        PrismatiXPlayerQA)

    add_custom_target(PrismatiXRequiredTests DEPENDS PrismatiXSDKTests)
    add_custom_target(PrismatiXRegularTests DEPENDS PrismatiXRequiredTests)
endif()

if(PRISMATIX_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "PRISMATIX_BUILD_FUZZERS requires Clang")
    endif()
    add_executable(PrismatiXParserFuzz Tests/ParserFuzz.cpp)
    target_link_libraries(PrismatiXParserFuzz PRIVATE PrismatiXRuntime)
    target_compile_options(PrismatiXParserFuzz PRIVATE -fsanitize=fuzzer,address,undefined)
    target_link_options(PrismatiXParserFuzz PRIVATE -fsanitize=fuzzer,address,undefined)
    if(BUILD_TESTING)
        add_test(NAME PrismatiX.Fuzz.Parser.Smoke
                 COMMAND PrismatiXParserFuzz -runs=100)
        set_tests_properties(PrismatiX.Fuzz.Parser.Smoke PROPERTIES LABELS "fuzz")
    endif()
endif()
