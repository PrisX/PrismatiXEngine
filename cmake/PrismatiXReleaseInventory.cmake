# Writes release-inventory.json at build time (cmake -P), so the engine commit
# it names (and LGPL-SOURCE.txt repeats) is the one the binaries were built
# from, not the one the tree was configured at. The file is rewritten only
# when it changes.
#
#   PX_SOURCE_DIR   the engine checkout
#   PX_TEMPLATE     PrismatiXEngine/PrismatiXReleaseInventory.json.in
#   PX_OUTPUT       the release-inventory.json to write
#   PRISMATIX_ENGINE_VERSION, PRISMATIX_TARGET_TRIPLE   as at configure time
cmake_minimum_required(VERSION 3.25)

foreach(_required PX_SOURCE_DIR PX_TEMPLATE PX_OUTPUT PRISMATIX_ENGINE_VERSION PRISMATIX_TARGET_TRIPLE)
    if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
        message(FATAL_ERROR "PrismatiXReleaseInventory: ${_required} is not set")
    endif()
endforeach()

execute_process(
    COMMAND git -c "safe.directory=${PX_SOURCE_DIR}" rev-parse HEAD
    WORKING_DIRECTORY "${PX_SOURCE_DIR}"
    OUTPUT_VARIABLE PRISMATIX_ENGINE_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE _commit_result
    ERROR_QUIET)
if(NOT _commit_result EQUAL 0 OR NOT PRISMATIX_ENGINE_COMMIT MATCHES "^[0-9a-fA-F]+$")
    set(PRISMATIX_ENGINE_COMMIT "0000000000000000000000000000000000000000")
endif()
string(LENGTH "${PRISMATIX_ENGINE_COMMIT}" _length)
if(NOT _length EQUAL 40)
    set(PRISMATIX_ENGINE_COMMIT "0000000000000000000000000000000000000000")
endif()
# Tracked files changed since that commit: the binaries are not exactly it.
execute_process(
    COMMAND git -c "safe.directory=${PX_SOURCE_DIR}" status --porcelain --untracked-files=no
    WORKING_DIRECTORY "${PX_SOURCE_DIR}"
    OUTPUT_VARIABLE _changes
    RESULT_VARIABLE _status_result
    ERROR_QUIET)
if(_status_result EQUAL 0 AND _changes STREQUAL "")
    set(PRISMATIX_ENGINE_TREE_CLEAN "true")
else()
    set(PRISMATIX_ENGINE_TREE_CLEAN "false")
endif()
configure_file("${PX_TEMPLATE}" "${PX_OUTPUT}" @ONLY)
