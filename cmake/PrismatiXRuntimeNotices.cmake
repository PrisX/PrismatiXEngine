# The runtime's shared libraries and their notices, from what the executables
# really load (vcpkg; Windows, Linux and macOS). Run in script mode (cmake -P)
# at build time for the build tree's share/PrismatiX and at install time for
# the installed runtime:
#
#   PX_PLATFORM         windows, linux or macos
#   PX_EXECUTABLES      the Player, Packager and Preview host (';'-separated)
#   PX_PLAYER           the Player among them
#   PX_SHARE            the share/PrismatiX folder to write
#   PX_BIN              where to install the libraries; empty: leave them be
#                       (Linux and macOS install them through CMake's
#                       runtime dependency set)
#   PX_VCPKG_INSTALLED  vcpkg's installed root; PX_TRIPLET its triplet
#   PX_VCPKG_ROOT       the vcpkg tool's root (downloads, triplets, registry)
#   PX_BASELINE         the vcpkg registry baseline commit (vcpkg-configuration.json)
#   PX_SOURCE_DIR       the engine checkout (LICENSE, cmake/bundled-notices)
#   PX_INVENTORY        release-inventory.json, written at build time (engine commit)
#   PX_WORK_DIR         a build-tree folder for intermediate files
#   PX_QUICKJS_DIR      the pinned QuickJS-NG source
#   PX_PLAYER_STATIC    vcpkg ports the Player links statically on every platform
#   PX_PLAYER_PORTS     vcpkg ports the executables link (vcpkg.json): those
#                       without a shared library of their own are compiled in
#   PX_LGPL_PORTS       ports under the LGPL, shipped as replaceable shared libraries
#   PX_DUMPBIN          dumpbin.exe (Windows), which lists each image's imports and delay-loads
#
# It writes licenses/<port>/ for every port whose code a library or the Player
# carries (with cmake/bundled-notices: third-party code inside those libraries
# whose licence the port's own file leaves out), notice-map.json (which
# library carries which ports), NOTICE.txt (the credits the licences ask for
# and the codec-patent note), LGPL-SOURCE.txt and lgpl-source/<port>/ (each
# LGPL library's complete corresponding source: the upstream archive vcpkg
# built, the port with its patches, the triplet and how to rebuild it). The
# Packager copies into a game's Notices/ exactly what its Player's libraries
# need (Engine/SDK/PackagerNotices.cpp) and checks the result against the
# files it ships (Engine/SDK/PackagerNoticeAudit.cpp). A library nothing maps,
# or an LGPL text no declared port explains, stops the build.
#
# UNVERIFIED on Linux and macOS: written and run on Windows only. The ELF and
# Mach-O paths (library names from lib/*.so* and lib/*.dylib, the system
# libraries left out) follow CMake's file(GET_RUNTIME_DEPENDENCIES) and the
# runtime dependency set in PrismatiXEngine/CMakeLists.txt; CI's
# check-package-notices step packs a game there and fails without a map.
cmake_minimum_required(VERSION 3.25)

foreach(_required PX_PLATFORM PX_EXECUTABLES PX_PLAYER PX_SHARE PX_VCPKG_INSTALLED PX_TRIPLET PX_BASELINE
        PX_SOURCE_DIR PX_QUICKJS_DIR PX_INVENTORY PX_WORK_DIR)
    if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
        message(FATAL_ERROR "PrismatiXRuntimeNotices: ${_required} is not set")
    endif()
endforeach()

# `cmake --install --prefix out/ci/runtime` hands the install step a relative
# prefix. Paths from it are made absolute against the working directory:
# file(GET_RUNTIME_DEPENDENCIES) resolves @loader_path and $ORIGIN from the
# executable's own path and refuses a relative result.
foreach(_path_variable PX_EXECUTABLES PX_PLAYER PX_SHARE PX_BIN)
    set(_absolute)
    foreach(_path IN LISTS ${_path_variable})
        get_filename_component(_path "${_path}" ABSOLUTE)
        list(APPEND _absolute "${_path}")
    endforeach()
    set(${_path_variable} "${_absolute}")
endforeach()

set(_triplet_root "${PX_VCPKG_INSTALLED}/${PX_TRIPLET}")
if(PX_PLATFORM STREQUAL "windows")
    if(NOT PX_DUMPBIN)
        message(FATAL_ERROR "PrismatiXRuntimeNotices: PX_DUMPBIN is not set")
    endif()
    set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM "windows+pe")
    set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL "dumpbin")
    set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND "${PX_DUMPBIN}")
    set(_library_regex "^${PX_TRIPLET}/bin/[^/]+\\.dll$")
    set(_system_regexes "[/\\\\][Ss][Yy][Ss][Tt][Ee][Mm]32[/\\\\]" "[/\\\\][Ss][Yy][Ss][Ww][Oo][Ww]64[/\\\\]")
elseif(PX_PLATFORM STREQUAL "linux")
    set(_library_regex "^${PX_TRIPLET}/lib/[^/]+\\.so(\\.[0-9.]+)?$")
    set(_system_regexes "^/lib/" "^/lib64/" "^/usr/lib/" "^/usr/lib64/")
elseif(PX_PLATFORM STREQUAL "macos")
    set(_library_regex "^${PX_TRIPLET}/lib/[^/]+\\.dylib$")
    set(_system_regexes "^/usr/lib/" "^/System/Library/")
else()
    message(FATAL_ERROR "PrismatiXRuntimeNotices: unknown PX_PLATFORM ${PX_PLATFORM}")
endif()

# Ports and the libraries they install (installed/vcpkg/info/<port>_<version>_<triplet>.list).
file(GLOB _lists "${PX_VCPKG_INSTALLED}/vcpkg/info/*_${PX_TRIPLET}.list")
set(_ports)
foreach(_list IN LISTS _lists)
    get_filename_component(_name "${_list}" NAME)
    string(REGEX REPLACE "_${PX_TRIPLET}\\.list$" "" _port_version "${_name}")
    string(REGEX MATCH "^[^_]+" _port "${_port_version}")
    list(APPEND _ports "${_port}")
    file(STRINGS "${_list}" _entries REGEX "${_library_regex}")
    # Code a library can carry compiled in: a static library or headers (a
    # port with neither, such as ffmpeg-bin2c, is a build tool).
    file(STRINGS "${_list}" _code REGEX "^${PX_TRIPLET}/(lib/[^/]+\\.(lib|a)|include/.+)$")
    set("_code_${_port}" "${_code}")
    set("_dlls_${_port}")
    foreach(_entry IN LISTS _entries)
        get_filename_component(_dll "${_entry}" NAME)
        string(TOLOWER "${_dll}" _key)
        set("_owner_${_key}" "${_port}")
        list(APPEND "_dlls_${_port}" "${_dll}")
    endforeach()
endforeach()

# Each port's dependencies (installed/vcpkg/status), to find the ports a
# library carries compiled in: those with no library of their own.
file(STRINGS "${PX_VCPKG_INSTALLED}/vcpkg/status" _status)
set(_current)
foreach(_line IN LISTS _status)
    if(_line MATCHES "^Package: (.+)$")
        set(_current "${CMAKE_MATCH_1}")
    elseif(_line MATCHES "^Depends: (.+)$" AND _current)
        string(REPLACE ", " ";" _depends "${CMAKE_MATCH_1}")
        foreach(_dependency IN LISTS _depends)
            string(REGEX REPLACE ":.*$" "" _dependency "${_dependency}")
            string(REGEX REPLACE "\\[.*$" "" _dependency "${_dependency}")
            list(APPEND "_depends_${_current}" "${_dependency}")
        endforeach()
    endif()
endforeach()

function(_px_embedded port out)
    set(_seen)
    set(_queue ${_depends_${port}})
    set(_embedded)
    while(_queue)
        list(POP_FRONT _queue _next)
        if(_next IN_LIST _seen OR NOT _next IN_LIST _ports)
            continue()
        endif()
        list(APPEND _seen "${_next}")
        # Build helpers (vcpkg-cmake, ...) are not code that ships.
        if(_next MATCHES "^vcpkg-")
            continue()
        endif()
        if(NOT _dlls_${_next} AND _code_${_next})
            list(APPEND _embedded "${_next}")
            list(APPEND _queue ${_depends_${_next}})
        endif()
    endwhile()
    set(${out} "${_embedded}" PARENT_SCOPE)
endfunction()

# What the executables load: imports and delay-loads, through each other.
# On macOS the installed Player looks in @executable_path/../Frameworks (a
# packed .app), which only resolves against the executable it belongs to.
set(_bundle_executable)
if(PX_PLATFORM STREQUAL "macos")
    set(_bundle_executable BUNDLE_EXECUTABLE "${PX_PLAYER}")
endif()
file(GET_RUNTIME_DEPENDENCIES
    ${_bundle_executable}
    EXECUTABLES ${PX_EXECUTABLES}
    RESOLVED_DEPENDENCIES_VAR _resolved
    UNRESOLVED_DEPENDENCIES_VAR _unresolved
    DIRECTORIES "${_triplet_root}/bin" "${_triplet_root}/lib"
    PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
    POST_EXCLUDE_REGEXES ${_system_regexes})
set(_libraries)
foreach(_path IN LISTS _resolved)
    # A build tree keeps copies beside its executables (vcpkg's app-local
    # deployment): a library is known by its name, and installed from vcpkg.
    get_filename_component(_name "${_path}" NAME)
    string(TOLOWER "${_name}" _key)
    if(DEFINED "_owner_${_key}")
        if(PX_PLATFORM STREQUAL "windows")
            list(APPEND _libraries "${_triplet_root}/bin/${_name}")
        else()
            list(APPEND _libraries "${_triplet_root}/lib/${_name}")
        endif()
    else()
        message(FATAL_ERROR "PrismatiXRuntimeNotices: ${_path} is loaded but belongs to no vcpkg port, so it has no notice")
    endif()
endforeach()
if(_unresolved)
    message(STATUS "PrismatiX runtime notices: left to the system: ${_unresolved}")
endif()
# The DirectX Shader Compiler loads dxil.dll itself to sign what it compiles.
foreach(_path IN LISTS _libraries)
    get_filename_component(_name "${_path}" NAME)
    if(_name STREQUAL "dxcompiler.dll" AND EXISTS "${_triplet_root}/bin/dxil.dll")
        list(APPEND _libraries "${_triplet_root}/bin/dxil.dll")
    endif()
endforeach()
list(REMOVE_DUPLICATES _libraries)
list(SORT _libraries)

if(PX_BIN)
    file(INSTALL ${_libraries} DESTINATION "${PX_BIN}")
endif()

# The Player's own ports: those it links with no shared library of their own
# (on Linux and macOS every port but the LGPL ones), and what they carry.
set(_player_static ${PX_PLAYER_STATIC})
foreach(_port IN LISTS PX_PLAYER_STATIC)
    if(NOT _port IN_LIST _ports)
        message(FATAL_ERROR "PrismatiXRuntimeNotices: PX_PLAYER_STATIC names ${_port}, which vcpkg did not install")
    endif()
endforeach()
foreach(_port IN LISTS PX_PLAYER_PORTS)
    if(_port IN_LIST _ports AND NOT _dlls_${_port} AND _code_${_port})
        list(APPEND _player_static "${_port}")
    endif()
endforeach()
foreach(_port IN LISTS _player_static)
    _px_embedded("${_port}" _embedded)
    list(APPEND _player_static ${_embedded})
endforeach()
list(REMOVE_DUPLICATES _player_static)
list(SORT _player_static)

# library -> ports it carries
set(_map_entries)
set(_notice_ports ${_player_static})
foreach(_path IN LISTS _libraries)
    get_filename_component(_dll "${_path}" NAME)
    string(TOLOWER "${_dll}" _key)
    if(NOT DEFINED "_owner_${_key}")
        message(FATAL_ERROR "PrismatiXRuntimeNotices: ${_dll} belongs to no vcpkg port, so it has no notice")
    endif()
    set(_port "${_owner_${_key}}")
    _px_embedded("${_port}" _embedded)
    set(_carried "${_port}" ${_embedded})
    list(APPEND _notice_ports ${_carried})
    list(TRANSFORM _carried PREPEND "\"")
    list(TRANSFORM _carried APPEND "\"")
    list(JOIN _carried ", " _carried)
    list(APPEND _map_entries "    \"${_dll}\": [${_carried}]")
endforeach()
list(REMOVE_DUPLICATES _notice_ports)
list(SORT _notice_ports)

# licenses/<port>/: exactly the ports something above carries.
file(REMOVE_RECURSE "${PX_SHARE}/licenses")
foreach(_port IN LISTS _notice_ports)
    set(_copyright "${_triplet_root}/share/${_port}/copyright")
    if(NOT EXISTS "${_copyright}")
        message(FATAL_ERROR "PrismatiXRuntimeNotices: port ${_port} ships code but has no share/${_port}/copyright")
    endif()
    file(COPY "${_copyright}" DESTINATION "${PX_SHARE}/licenses/${_port}")
    file(READ "${_copyright}" _text)
    string(FIND "${_text}" "GNU LESSER GENERAL PUBLIC LICENSE" _lgpl)
    if(NOT _lgpl EQUAL -1 AND NOT _port IN_LIST PX_LGPL_PORTS)
        message(FATAL_ERROR "PrismatiXRuntimeNotices: ${_port} carries an LGPL text but is not in PX_LGPL_PORTS "
            "(it must ship as a replaceable shared library with LGPL-SOURCE.txt)")
    endif()
endforeach()
file(GLOB _quickjs_notices "${PX_QUICKJS_DIR}/LICENSE*" "${PX_QUICKJS_DIR}/COPYING*")
if(NOT _quickjs_notices)
    message(FATAL_ERROR "PrismatiXRuntimeNotices: the pinned QuickJS-NG source has no LICENSE")
endif()
file(COPY ${_quickjs_notices} DESTINATION "${PX_SHARE}/licenses/quickjs-ng")

# Third-party code inside those ports whose notice the port's own file leaves
# out (cmake/bundled-notices/bundled-notices.json, shared with the Web build).
set(_bundled_root "${PX_SOURCE_DIR}/cmake/bundled-notices")
file(READ "${_bundled_root}/bundled-notices.json" _bundled)
string(JSON _bundled_count LENGTH "${_bundled}" notices)
math(EXPR _bundled_last "${_bundled_count} - 1")
foreach(_index RANGE 0 ${_bundled_last})
    string(JSON _file GET "${_bundled}" notices ${_index} file)
    string(JSON _targets_count LENGTH "${_bundled}" notices ${_index} native)
    if(_targets_count EQUAL 0)
        continue()
    endif()
    math(EXPR _targets_last "${_targets_count} - 1")
    foreach(_target RANGE 0 ${_targets_last})
        string(JSON _port GET "${_bundled}" notices ${_index} native ${_target})
        if(NOT _port IN_LIST _ports AND NOT _port STREQUAL "quickjs-ng")
            message(FATAL_ERROR "PrismatiXRuntimeNotices: bundled-notices.json names port ${_port} for ${_file}, "
                "which vcpkg did not install: remove or correct the entry")
        endif()
        if(_port IN_LIST _notice_ports OR _port STREQUAL "quickjs-ng")
            file(COPY "${_bundled_root}/${_file}" DESTINATION "${PX_SHARE}/licenses/${_port}")
        endif()
    endforeach()
endforeach()

set(_player_ports ${_player_static} "quickjs-ng")
list(TRANSFORM _player_ports PREPEND "\"")
list(TRANSFORM _player_ports APPEND "\"")
list(JOIN _player_ports ", " _player_ports)
set(_lgpl_present)
foreach(_port IN LISTS PX_LGPL_PORTS)
    if(_port IN_LIST _notice_ports)
        list(APPEND _lgpl_present "${_port}")
    endif()
endforeach()
set(_lgpl_json ${_lgpl_present})
list(TRANSFORM _lgpl_json PREPEND "\"")
list(TRANSFORM _lgpl_json APPEND "\"")
list(JOIN _lgpl_json ", " _lgpl_json)
list(JOIN _map_entries ",\n" _map_text)
file(WRITE "${PX_SHARE}/notice-map.json"
"{\n  \"format\": \"PrismatiXNoticeMap\",\n  \"schemaRevision\": 1,\n"
"  \"libraries\": {\n${_map_text}\n  },\n"
"  \"player\": [${_player_ports}],\n"
"  \"lgpl\": [${_lgpl_json}],\n"
"  \"files\": [\"LICENSE\", \"NOTICE.txt\", \"LGPL-SOURCE.txt\", \"THIRD_PARTY_NOTICES.md\"]\n}\n")

# NOTICE.txt: the sentences the licences ask a binary to carry.
string(CONCAT _notice "This game runs on the PrismatiX engine, Copyright (c) 2026 Owen Liu,\n"
    "under the MIT licence (LICENSE). Each library it ships has its licence, and\n"
    "the notices of code it includes from others, under licenses/<library>/.\n\n")
if("freetype" IN_LIST _notice_ports)
    string(APPEND _notice "Portions of this software are copyright (c) 2026 The FreeType Project\n"
        "(https://freetype.org). All rights reserved.\n")
endif()
if("libjpeg-turbo" IN_LIST _notice_ports OR "ffmpeg" IN_LIST _notice_ports)
    string(APPEND _notice "This software is based in part on the work of the Independent JPEG Group.\n")
endif()
string(APPEND _notice "\nVideo and audio codecs (for example H.264 and AAC) may be covered by\n"
    "patents in some countries; licensing them for a game that uses them is the\n"
    "game author's responsibility.\n")
file(WRITE "${PX_SHARE}/NOTICE.txt" "${_notice}")

# The engine commit these binaries were built from (written at build time).
file(READ "${PX_INVENTORY}" _inventory)
string(JSON _engine_commit GET "${_inventory}" engineCommit)
string(JSON _engine_clean ERROR_VARIABLE _no_clean GET "${_inventory}" engineTreeClean)

# lgpl-source/<port>/: the complete corresponding source of an LGPL port, as
# vcpkg built it: the upstream archive (SHA-512 from the port's SBOM), the
# port's files (each SHA-256 from the SBOM), the triplet and its features.
function(_px_sha_matches file algorithm expected out)
    set(${out} FALSE PARENT_SCOPE)
    if(EXISTS "${file}" AND NOT IS_DIRECTORY "${file}")
        file(${algorithm} "${file}" _actual)
        string(TOLOWER "${expected}" expected)
        if(_actual STREQUAL expected)
            set(${out} TRUE PARENT_SCOPE)
        endif()
    endif()
endfunction()

# Whether `directory` holds every port file ("name|sha256") with its hash.
function(_px_port_tree_matches directory files out)
    set(${out} FALSE PARENT_SCOPE)
    if(NOT IS_DIRECTORY "${directory}" OR NOT files)
        return()
    endif()
    foreach(_entry IN LISTS files)
        string(REPLACE "|" ";" _entry "${_entry}")
        list(GET _entry 0 _name)
        list(GET _entry 1 _sha)
        _px_sha_matches("${directory}/${_name}" SHA256 "${_sha}" _match)
        if(NOT _match)
            return()
        endif()
    endforeach()
    set(${out} TRUE PARENT_SCOPE)
endfunction()

function(_px_lgpl_source port out_version out_archive)
    set(_spdx_path "${_triplet_root}/share/${port}/vcpkg.spdx.json")
    if(NOT EXISTS "${_spdx_path}")
        message(FATAL_ERROR "PrismatiXRuntimeNotices: ${port} has no share/${port}/vcpkg.spdx.json to find its source")
    endif()
    file(READ "${_spdx_path}" _spdx)
    set(_version)
    set(_tree)
    set(_archive_url)
    set(_archive_sha)
    set(_archive_name)
    string(JSON _packages LENGTH "${_spdx}" packages)
    math(EXPR _last "${_packages} - 1")
    foreach(_i RANGE 0 ${_last})
        string(JSON _id GET "${_spdx}" packages ${_i} SPDXID)
        string(JSON _location GET "${_spdx}" packages ${_i} downloadLocation)
        if(_id STREQUAL "SPDXRef-port")
            string(JSON _version GET "${_spdx}" packages ${_i} versionInfo)
            string(REGEX REPLACE "^git\\+https://github.com/microsoft/vcpkg@" "" _tree "${_location}")
        elseif(_id MATCHES "^SPDXRef-resource-" AND NOT _archive_url)
            if(NOT _location MATCHES "^git\\+https://github.com/([^/@]+)/([^/@]+)@(.+)$")
                message(FATAL_ERROR "PrismatiXRuntimeNotices: ${port}'s source is not a GitHub archive (${_location}); "
                    "teach cmake/PrismatiXRuntimeNotices.cmake where it comes from")
            endif()
            set(_owner "${CMAKE_MATCH_1}")
            set(_repo "${CMAKE_MATCH_2}")
            set(_ref "${CMAKE_MATCH_3}")
            string(REPLACE "/" "-" _ref_name "${_ref}")
            set(_archive_name "${_owner}-${_repo}-${_ref_name}.tar.gz")
            set(_archive_url "https://github.com/${_owner}/${_repo}/archive/${_ref}.tar.gz")
            string(JSON _archive_sha GET "${_spdx}" packages ${_i} checksums 0 checksumValue)
        endif()
    endforeach()
    if(NOT _version OR NOT _tree OR NOT _archive_url)
        message(FATAL_ERROR "PrismatiXRuntimeNotices: ${port}'s vcpkg.spdx.json names no version, port tree or source")
    endif()
    set(_destination "${PX_SHARE}/lgpl-source/${port}")
    file(MAKE_DIRECTORY "${_destination}/vcpkg-port")
    # The upstream archive: vcpkg's download cache, or GitHub (same SHA-512).
    _px_sha_matches("${_destination}/${_archive_name}" SHA512 "${_archive_sha}" _have)
    if(NOT _have)
        set(_found)
        foreach(_downloads "$ENV{VCPKG_DOWNLOADS}" "${PX_VCPKG_ROOT}/downloads")
            if(_downloads AND NOT _found)
                _px_sha_matches("${_downloads}/${_archive_name}" SHA512 "${_archive_sha}" _match)
                if(_match)
                    set(_found "${_downloads}/${_archive_name}")
                endif()
            endif()
        endforeach()
        if(_found)
            file(COPY_FILE "${_found}" "${_destination}/${_archive_name}" ONLY_IF_DIFFERENT)
        else()
            file(DOWNLOAD "${_archive_url}" "${_destination}/${_archive_name}"
                EXPECTED_HASH "SHA512=${_archive_sha}" STATUS _download TLS_VERIFY ON)
            list(GET _download 0 _download_code)
            if(NOT _download_code EQUAL 0)
                message(FATAL_ERROR "PrismatiXRuntimeNotices: ${port}'s source ${_archive_name} is in no vcpkg download "
                    "cache and could not be downloaded (${_download}); run vcpkg install once without a binary cache")
            endif()
        endif()
    endif()
    # The port's files, from wherever vcpkg keeps that exact tree.
    string(JSON _files LENGTH "${_spdx}" files)
    math(EXPR _last "${_files} - 1")
    set(_port_files)
    foreach(_i RANGE 0 ${_last})
        string(JSON _id GET "${_spdx}" files ${_i} SPDXID)
        if(_id MATCHES "^SPDXRef-port-file-")
            string(JSON _name GET "${_spdx}" files ${_i} fileName)
            string(REGEX REPLACE "^\\./" "" _name "${_name}")
            string(JSON _sha GET "${_spdx}" files ${_i} checksums 0 checksumValue)
            list(APPEND _port_files "${_name}|${_sha}")
        endif()
    endforeach()
    set(_port_dir)
    foreach(_candidate "${PX_SOURCE_DIR}/vcpkg/overlay-ports/${port}"
            "$ENV{LOCALAPPDATA}/vcpkg/registries/git-trees/${_tree}"
            "$ENV{XDG_CACHE_HOME}/vcpkg/registries/git-trees/${_tree}"
            "$ENV{HOME}/.cache/vcpkg/registries/git-trees/${_tree}"
            "${PX_VCPKG_ROOT}/ports/${port}")
        if(NOT _port_dir)
            _px_port_tree_matches("${_candidate}" "${_port_files}" _match)
            if(_match)
                set(_port_dir "${_candidate}")
            endif()
        endif()
    endforeach()
    # A registry clone holds the tree even when vcpkg restored the port from a binary cache.
    foreach(_git "$ENV{LOCALAPPDATA}/vcpkg/registries/git" "$ENV{XDG_CACHE_HOME}/vcpkg/registries/git"
            "$ENV{HOME}/.cache/vcpkg/registries/git" "${PX_VCPKG_ROOT}/.git")
        if(NOT _port_dir AND IS_DIRECTORY "${_git}")
            set(_extracted "${PX_WORK_DIR}/vcpkg-port-trees/${_tree}")
            if(NOT EXISTS "${_extracted}")
                file(MAKE_DIRECTORY "${PX_WORK_DIR}/vcpkg-port-trees")
                execute_process(COMMAND git "--git-dir=${_git}" archive --format=tar
                    "--output=${_extracted}.tar" "${_tree}" RESULT_VARIABLE _archived ERROR_QUIET OUTPUT_QUIET)
                if(_archived EQUAL 0)
                    file(ARCHIVE_EXTRACT INPUT "${_extracted}.tar" DESTINATION "${_extracted}")
                endif()
                file(REMOVE "${_extracted}.tar")
            endif()
            _px_port_tree_matches("${_extracted}" "${_port_files}" _match)
            if(_match)
                set(_port_dir "${_extracted}")
            endif()
        endif()
    endforeach()
    if(NOT _port_dir)
        message(FATAL_ERROR "PrismatiXRuntimeNotices: the vcpkg port ${port} ${_version} (tree ${_tree}) is in no "
            "registry cache or ports folder here; run vcpkg install once so it fetches the port")
    endif()
    file(REMOVE_RECURSE "${_destination}/vcpkg-port")
    foreach(_entry IN LISTS _port_files)
        string(REPLACE "|" ";" _entry "${_entry}")
        list(GET _entry 0 _name)
        get_filename_component(_subdirectory "${_name}" DIRECTORY)
        file(COPY "${_port_dir}/${_name}" DESTINATION "${_destination}/vcpkg-port/${_subdirectory}")
    endforeach()
    # The triplet the port was built with and the features it was built with.
    set(_triplet_file)
    foreach(_candidate "${PX_SOURCE_DIR}/vcpkg/triplets/${PX_TRIPLET}.cmake"
            "${PX_VCPKG_ROOT}/triplets/${PX_TRIPLET}.cmake" "${PX_VCPKG_ROOT}/triplets/community/${PX_TRIPLET}.cmake")
        if(NOT _triplet_file AND EXISTS "${_candidate}")
            set(_triplet_file "${_candidate}")
        endif()
    endforeach()
    file(REMOVE_RECURSE "${_destination}/triplet")
    if(_triplet_file)
        file(COPY "${_triplet_file}" DESTINATION "${_destination}/triplet")
    endif()
    set(_features)
    if(EXISTS "${_triplet_root}/share/${port}/vcpkg_abi_info.txt")
        file(STRINGS "${_triplet_root}/share/${port}/vcpkg_abi_info.txt" _features REGEX "^features ")
        string(REGEX REPLACE "^features " "" _features "${_features}")
        file(COPY "${_triplet_root}/share/${port}/vcpkg_abi_info.txt" DESTINATION "${_destination}")
    endif()
    string(REPLACE "\;" "," _feature_list "${_features}")
    string(REPLACE ";" "," _feature_list "${_feature_list}")
    file(WRITE "${_destination}/BUILD.txt"
        "${port} ${_version} (version#vcpkg port version), as this runtime's ${port} libraries were built\n\n"
        "${_archive_name}\n  The upstream source: ${_archive_url}\n  SHA-512 ${_archive_sha}\n\n"
        "vcpkg-port/\n  The vcpkg port (portfile.cmake and every patch applied), tree ${_tree} of\n"
        "  https://github.com/microsoft/vcpkg (registry baseline ${PX_BASELINE}).\n\n"
        "triplet/\n  The vcpkg triplet ${PX_TRIPLET} (compiler and linkage settings).\n\n"
        "vcpkg_abi_info.txt\n  vcpkg's record of every input of this build.\n\n"
        "Rebuild (vcpkg at that baseline):\n"
        "  vcpkg install \"${port}[${_feature_list}]:${PX_TRIPLET}\" --overlay-ports=vcpkg-port --overlay-triplets=triplet\n")
    # Nothing else stays here (an archive of an earlier version, for one).
    file(GLOB _present RELATIVE "${_destination}" "${_destination}/*")
    foreach(_entry IN LISTS _present)
        if(NOT _entry MATCHES "^(vcpkg-port|triplet|BUILD\\.txt|vcpkg_abi_info\\.txt)$" AND
           NOT _entry STREQUAL _archive_name)
            file(REMOVE_RECURSE "${_destination}/${_entry}")
        endif()
    endforeach()
    set(${out_version} "${_version}" PARENT_SCOPE)
    set(${out_archive} "${_archive_name}" PARENT_SCOPE)
endfunction()

file(GLOB _stale_sources RELATIVE "${PX_SHARE}/lgpl-source" "${PX_SHARE}/lgpl-source/*")
foreach(_entry IN LISTS _stale_sources)
    if(NOT _entry IN_LIST _lgpl_present)
        file(REMOVE_RECURSE "${PX_SHARE}/lgpl-source/${_entry}")
    endif()
endforeach()

# LGPL-SOURCE.txt: where the LGPL libraries' exact source is, the offer, and
# how a player replaces them.
string(CONCAT _offer "LGPL libraries in this game: their source, and how to replace them\n"
    "=================================================================\n\n"
    "This game ships the following libraries under the GNU Lesser General Public License\n"
    "(licenses/<port>/copyright holds each licence text). They are separate shared\n"
    "libraries, not compiled into the game. Their complete corresponding source ships with\n"
    "the game, in the lgpl-source folder beside this file:\n\n")
foreach(_port IN LISTS _lgpl_present)
    _px_lgpl_source("${_port}" _version _archive)
    set(_files ${_dlls_${_port}})
    set(_shipped)
    foreach(_path IN LISTS _libraries)
        get_filename_component(_dll "${_path}" NAME)
        if(_dll IN_LIST _files)
            list(APPEND _shipped "${_dll}")
        endif()
    endforeach()
    list(JOIN _shipped ", " _shipped)
    string(APPEND _offer "- ${_port} ${_version}: ${_shipped}\n"
        "  lgpl-source/${_port}/${_archive}: the upstream source\n"
        "  lgpl-source/${_port}/vcpkg-port/: the vcpkg port (portfile.cmake, every patch applied),\n"
        "    also at https://github.com/microsoft/vcpkg/tree/${PX_BASELINE}/ports/${_port}\n"
        "  lgpl-source/${_port}/BUILD.txt: the triplet, the features and how to rebuild it\n"
        "  (no GPL or non-free parts are configured).\n")
endforeach()
if(_engine_clean STREQUAL "false")
    set(_engine_state " (built with uncommitted changes)")
else()
    set(_engine_state "")
endif()
string(APPEND _offer "\nThe engine that links them: https://github.com/PrisX/PrismatiXEngine at commit\n"
    "${_engine_commit}${_engine_state} (vcpkg.json and vcpkg-configuration.json there select these ports).\n\n"
    "Written offer: for at least three years after this engine version was released, Owen Liu (the\n"
    "PrismatiX project, https://github.com/PrisX/PrismatiXEngine/issues) will give anyone who asks a\n"
    "copy of the complete corresponding source of these libraries, for no more than the cost of\n"
    "making the copy. The game's own author may make the same offer for their release.\n\n"
    "Replacing a library: the game loads these libraries from the folder beside its executable (or\n"
    "from its engine or lib folder in a bundled layout). Build the library from the source above,\n"
    "changed as you like, with the same configuration and version (so its exported functions match),\n"
    "and put your build in place of the shipped file of the same name. The game does not check those\n"
    "files when it starts, so it then runs with your build (an update file made for the original\n"
    "release compares them and may then decline to install).\n")
file(WRITE "${PX_SHARE}/LGPL-SOURCE.txt" "${_offer}")

list(LENGTH _libraries _count)
list(LENGTH _notice_ports _ports_count)
message(STATUS "PrismatiX runtime notices: ${_count} libraries, ${_ports_count} ports, LGPL: ${_lgpl_present}")
