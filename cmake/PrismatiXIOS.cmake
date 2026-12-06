# iOS Player app bundles (experimental; docs/shipping.md, iOS).
#
# Included by PrismatiXEngine/CMakeLists.txt when CMAKE_SYSTEM_NAME is iOS
# (the ios-arm64 and ios-simulator-arm64 presets). Each Player becomes
# <build>/ios/<variant>/<target>.app with a minimal Info.plist, next to
# prismatix-player.json, which `prismatix pack --target ios --ios-player`
# reads. The bundle carries no game: pack copies a packed game into a copy
# of it, writes the game's Info.plist, launch screen and icons, and signs it.
# SDL3 provides the UIKit application delegate and the iOS lifecycle events
# that Engine/Platform/AppLifecycle handles; SDL_GPU renders with Metal.

if(NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET OR CMAKE_OSX_DEPLOYMENT_TARGET STREQUAL "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "15.0")
endif()
if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
    set(PRISMATIX_IOS_SDK "iphonesimulator")
else()
    set(PRISMATIX_IOS_SDK "iphoneos")
endif()

function(prismatix_ios_player_bundle target variant)
    set(output "${CMAKE_BINARY_DIR}/ios/${variant}")
    if(variant STREQUAL "qa")
        set(identifier "dev.prismatix.player.qa")
    else()
        set(identifier "dev.prismatix.player")
    endif()
    set_target_properties(${target} PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/cmake/ios/Info.plist.in"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${identifier}"
        MACOSX_BUNDLE_BUNDLE_NAME "${target}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PRISMATIX_ENGINE_VERSION_NUMERIC}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PRISMATIX_ENGINE_VERSION_NUMERIC}"
        RUNTIME_OUTPUT_DIRECTORY "${output}"
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2")
    # The linker signs arm64 code ad hoc; `pack --target ios` re-signs the
    # whole game bundle (ad hoc for the simulator, your identity for devices).
    file(WRITE "${output}/prismatix-player.json"
        "{\"format\": \"PrismatiXIOSPlayer\", \"schemaRevision\": 1, \"variant\": \"${variant}\", "
        "\"sdk\": \"${PRISMATIX_IOS_SDK}\", \"bundle\": \"${target}.app\", \"executable\": \"${target}\", "
        "\"minimumOsVersion\": \"${CMAKE_OSX_DEPLOYMENT_TARGET}\", \"engineVersion\": \"${PRISMATIX_ENGINE_VERSION}\", "
        "\"sdlVersion\": \"${SDL3_VERSION}\"}\n")
endfunction()
