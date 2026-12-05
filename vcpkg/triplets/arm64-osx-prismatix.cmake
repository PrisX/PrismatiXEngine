# vcpkg's arm64-osx triplet (static libraries), plus the PrismatiX licence rule:
# FFmpeg and FriBidi are LGPL, so they are built as shared libraries
# (.dylib) that the runtime installs in lib/ (Frameworks/ in a packed .app)
# and a player can replace. Everything else links statically. UNVERIFIED:
# written on Windows, not yet built; CI's check-lgpl-linkage step (otool -L)
# fails if either ends up linked statically.
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Darwin)
set(VCPKG_OSX_ARCHITECTURES arm64)

if(PORT MATCHES "^(ffmpeg|fribidi)$")
    set(VCPKG_LIBRARY_LINKAGE dynamic)
endif()
