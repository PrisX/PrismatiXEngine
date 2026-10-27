# vcpkg's community arm64-ios triplet, plus PrismatiX choices (experimental
# iOS Player; the ios-arm64 CMake preset):
# - iOS 15.0, matching CMAKE_OSX_DEPLOYMENT_TARGET in the preset.
# - Static libraries linked into the Player executable (an iOS app may not
#   carry loose dylibs). FFmpeg is LGPL: a game shipped on the App Store with
#   it statically linked must still let users relink (docs/shipping.md, iOS).
# - Release only: the iOS Player is always built as Release.
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_BUILD_TYPE release)
set(VCPKG_CMAKE_SYSTEM_NAME iOS)
set(VCPKG_OSX_DEPLOYMENT_TARGET 15.0)
set(VCPKG_OSX_SYSROOT iphoneos)
