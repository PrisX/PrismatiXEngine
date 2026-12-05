# The runtime's shared libraries and their notices, from what the executables
# really load (Windows, vcpkg). Run in script mode (cmake -P) at build time
# for the build tree's share/PrismatiX and at install time for the installed
# runtime:
#
#   PX_EXECUTABLES      the Player, Packager and Preview host (';'-separated)
#   PX_PLAYER           the Player among them
#   PX_SHARE            the share/PrismatiX folder to write
#   PX_BIN              where to install the libraries; empty: leave them be
#   PX_VCPKG_INSTALLED  vcpkg's installed root; PX_TRIPLET its triplet
#   PX_BASELINE         the vcpkg registry baseline commit (vcpkg-configuration.json)
#   PX_SOURCE_DIR       the engine checkout (LICENSE, fonts' OFL)
#   PX_QUICKJS_DIR      the pinned QuickJS-NG source
#   PX_PLAYER_STATIC    vcpkg ports compiled into the Player (no library of their own)
#   PX_LGPL_PORTS       ports under the LGPL, shipped as replaceable shared libraries
#   PX_DUMPBIN          dumpbin.exe, which lists each image's imports and delay-loads
#
# It writes licenses/<port>/ for every port whose code a library or the Player
# carries, notice-map.json (which library carries which ports), NOTICE.txt
# (the credits the licences ask for and the codec-patent note) and
# LGPL-SOURCE.txt. The Packager copies into a game's Notices/ exactly what its
# Player's libraries need (Engine/SDK/PackagerNotices.cpp). A library nothing
# maps, or an LGPL text no declared port explains, stops the build.
cmake_minimum_required(VERSION 3.25)

foreach(_required PX_EXECUTABLES PX_PLAYER PX_SHARE PX_VCPKG_INSTALLED PX_TRIPLET PX_BASELINE
        PX_SOURCE_DIR PX_QUICKJS_DIR PX_DUMPBIN)
    if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
        message(FATAL_ERROR "PrismatiXRuntimeNotices: ${_required} is not set")
    endif()
endforeach()

set(_triplet_root "${PX_VCPKG_INSTALLED}/${PX_TRIPLET}")
set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM "windows+pe")
set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL "dumpbin")
set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND "${PX_DUMPBIN}")

# Ports and the libraries they install (installed/vcpkg/info/<port>_<version>_<triplet>.list).
file(GLOB _lists "${PX_VCPKG_INSTALLED}/vcpkg/info/*_${PX_TRIPLET}.list")
set(_ports)
foreach(_list IN LISTS _lists)
    get_filename_component(_stem "${_list}" NAME_WE)
    get_filename_component(_name "${_list}" NAME)
    string(REGEX REPLACE "_${PX_TRIPLET}\\.list$" "" _port_version "${_name}")
    string(REGEX MATCH "^[^_]+" _port "${_port_version}")
    string(REGEX REPLACE "^[^_]+_" "" _version "${_port_version}")
    list(APPEND _ports "${_port}")
    set("_version_${_port}" "${_version}")
    file(STRINGS "${_list}" _entries REGEX "^${PX_TRIPLET}/bin/[^/]+\\.dll$")
    # Code a library can carry compiled in: a static library or headers (a
    # port with neither, such as ffmpeg-bin2c, is a build tool).
    file(STRINGS "${_list}" _code REGEX "^${PX_TRIPLET}/(lib/[^/]+\\.lib|include/.+)$")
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
file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES ${PX_EXECUTABLES}
    RESOLVED_DEPENDENCIES_VAR _resolved
    UNRESOLVED_DEPENDENCIES_VAR _unresolved
    DIRECTORIES "${_triplet_root}/bin"
    PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
    POST_EXCLUDE_REGEXES "[/\\\\][Ss][Yy][Ss][Tt][Ee][Mm]32[/\\\\]" "[/\\\\][Ss][Yy][Ss][Ww][Oo][Ww]64[/\\\\]")
set(_libraries)
foreach(_path IN LISTS _resolved)
    # A build tree keeps copies beside its executables (vcpkg's app-local
    # deployment): a library is known by its name, and installed from vcpkg.
    get_filename_component(_name "${_path}" NAME)
    string(TOLOWER "${_name}" _key)
    if(DEFINED "_owner_${_key}")
        list(APPEND _libraries "${_triplet_root}/bin/${_name}")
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

# library -> ports it carries
set(_map_entries)
set(_notice_ports ${PX_PLAYER_STATIC})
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
# The Player's own fallback font (Resources/Fonts) and its licence.
file(COPY "${PX_SOURCE_DIR}/Resources/Fonts/OFL-1.1.txt" DESTINATION "${PX_SHARE}/licenses/fonts")
# The stock fonts `create` and `add fonts` give every language (Noto Sans
# CJK 2.004, packages/cli/templates/fonts): a game ships one or more of them.
file(COPY_FILE "${PX_SOURCE_DIR}/packages/cli/templates/fonts/OFL-1.1.txt"
    "${PX_SHARE}/licenses/fonts/Noto-Sans-CJK-OFL-1.1.txt")

set(_player_ports ${PX_PLAYER_STATIC} "quickjs-ng" "fonts")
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
    "under the MIT licence (LICENSE). Each library it ships has its licence\n"
    "under licenses/<library>/.\n\n")
if("freetype" IN_LIST _notice_ports)
    string(APPEND _notice "Portions of this software are copyright (c) 2026 The FreeType Project\n"
        "(https://freetype.org). All rights reserved.\n")
endif()
if("libjpeg-turbo" IN_LIST _notice_ports)
    string(APPEND _notice "This software is based in part on the work of the Independent JPEG Group.\n")
endif()
string(APPEND _notice "\nVideo and audio codecs (for example H.264 and AAC) may be covered by\n"
    "patents in some countries; licensing them for a game that uses them is the\n"
    "game author's responsibility.\n")
file(WRITE "${PX_SHARE}/NOTICE.txt" "${_notice}")

# LGPL-SOURCE.txt: where the LGPL libraries' exact source is, the offer, and
# how a player replaces them.
string(CONCAT _offer "LGPL libraries in this game: their source, and how to replace them\n"
    "=================================================================\n\n"
    "This game ships the following libraries under the GNU Lesser General Public License\n"
    "(licenses/<port>/copyright holds each licence text). They are separate shared\n"
    "libraries, not compiled into the game:\n\n")
foreach(_port IN LISTS _lgpl_present)
    set(_files ${_dlls_${_port}})
    set(_shipped)
    foreach(_path IN LISTS _libraries)
        get_filename_component(_dll "${_path}" NAME)
        if(_dll IN_LIST _files)
            list(APPEND _shipped "${_dll}")
        endif()
    endforeach()
    list(JOIN _shipped ", " _shipped)
    string(APPEND _offer "- ${_port} ${_version_${_port}}: ${_shipped}\n"
        "  Built by the vcpkg port at\n"
        "  https://github.com/microsoft/vcpkg/tree/${PX_BASELINE}/ports/${_port}\n"
        "  Its portfile.cmake names the upstream source archive and its SHA-512;\n"
        "  every patch applied is a file in that folder; the configure options are\n"
        "  in portfile.cmake (no GPL or non-free parts).\n")
endforeach()
string(APPEND _offer "\nThe engine that links them: https://github.com/PrisX/PrismatiXEngine (vcpkg.json and\n"
    "vcpkg-configuration.json at the engine version in release-inventory.json select these ports).\n\n"
    "Written offer: for at least three years after this engine version was released, Owen Liu (the\n"
    "PrismatiX project, https://github.com/PrisX/PrismatiXEngine/issues) will give anyone who asks a\n"
    "copy of the complete corresponding source of these libraries, for no more than the cost of\n"
    "making the copy. The game's own author may make the same offer for their release.\n\n"
    "Replacing a library: the game loads these DLLs from the folder beside its executable (or from\n"
    "its engine folder in a bundled layout). Build the library from the source above, changed as you\n"
    "like, with the same configuration and version (so its exported functions match), and put your\n"
    "DLL in place of the shipped file of the same name. The game does not check those files\n"
    "when it starts, so it then runs with your build (an update file made for the original\n"
    "release compares them and may then decline to install).\n")
file(WRITE "${PX_SHARE}/LGPL-SOURCE.txt" "${_offer}")

list(LENGTH _libraries _count)
list(LENGTH _notice_ports _ports_count)
message(STATUS "PrismatiX runtime notices: ${_count} libraries, ${_ports_count} ports, LGPL: ${_lgpl_present}")
