if(NOT DEFINED PREVIEW_HOST OR NOT EXISTS "${PREVIEW_HOST}")
    message(FATAL_ERROR "PreviewHost executable is missing")
endif()
if(NOT DEFINED FIXTURE_ROOT OR NOT EXISTS "${FIXTURE_ROOT}/project.pxproject")
    message(FATAL_ERROR "PreviewHost fixture is missing")
endif()
if(NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "PreviewHost save pages work directory is missing")
endif()

# A save screen with page tabs binds saveLoad.page<N> and saveLoad.pageText,
# which the Player publishes. The Preview Host publishes them too (as many
# pages as player.saveLayout asks, ten at least), so such a screen loads in
# Preview instead of failing the whole project (PXUI2116).
set(root "${WORK_DIR}/project")
file(REMOVE_RECURSE "${root}")
file(COPY "${FIXTURE_ROOT}/" DESTINATION "${root}")
file(READ "${root}/Content/UI/ComponentScene.pxui" SCENE)
string(REGEX REPLACE "\"bindings\"[ \t\r\n]*:[ \t\r\n]*{}" "\"bindings\": {\"visible\": {\"path\": \"saveLoad.page12\"}}" SCENE "${SCENE}")
string(FIND "${SCENE}" "saveLoad.page12" BOUND_AT)
if(BOUND_AT EQUAL -1)
    message(FATAL_ERROR "The fixture scene has no empty bindings to bind a page tab to")
endif()
file(WRITE "${root}/Content/UI/SavePages.pxui" "${SCENE}")
file(READ "${root}/project.pxproject" PROJECT)
set(ENTRY "\"uiEntryPoints\": {\"title\": \"Content/UI/ComponentScene.pxui\"}")
string(FIND "${PROJECT}" "${ENTRY}" ENTRY_AT)
if(ENTRY_AT EQUAL -1)
    message(FATAL_ERROR "The fixture no longer declares its title screen the way this test expects")
endif()
string(REPLACE "${ENTRY}" "\"uiEntryPoints\": {\"title\": \"Content/UI/ComponentScene.pxui\", \"save\": \"Content/UI/SavePages.pxui\"}" PROJECT "${PROJECT}")
# Twelve pages: more than the ten every project gets.
string(REPLACE "\"settings\": {" "\"settings\": {\"player.saveLayout\": {\"pages\": 12},\n    " PROJECT_WITH_PAGES "${PROJECT}")
if(PROJECT_WITH_PAGES STREQUAL PROJECT)
    string(REGEX REPLACE "^[ \t\r\n]*{" "{\"settings\": {\"player.saveLayout\": {\"pages\": 12}}," PROJECT_WITH_PAGES "${PROJECT}")
endif()
file(WRITE "${root}/project.pxproject" "${PROJECT_WITH_PAGES}")

file(TO_CMAKE_PATH "${WORK_DIR}" WORK_ROOT)
set(ENVELOPE "\"protocol\":\"PrismatiXPreviewProtocol\",\"schemaRevision\":1,\"protocolVersion\":1,\"sessionId\":\"save-pages-session\"")
set(INPUT "{\"type\":\"hello\",${ENVELOPE},\"requestId\":\"hello-pages\",\"documentId\":\"\",\"revision\":0}\n")
string(APPEND INPUT "{\"type\":\"applyRuntimeIr\",${ENVELOPE},\"requestId\":\"apply-pages\",\"documentId\":\"script-debug-document\",\"revision\":1,\"projectRoot\":\"${WORK_ROOT}/project\",\"committedRevision\":1,\"irPath\":\"debug.pxir\"}\n")
# The screen itself, previewed as Studio previews a screen it edits.
string(APPEND INPUT "{\"type\":\"applyUiScene\",${ENVELOPE},\"requestId\":\"preview-pages\",\"documentId\":\"60606060-6060-4060-8060-606060606060\",\"revision\":7,\"projectRoot\":\"${WORK_ROOT}/project\",\"sceneId\":\"60606060-6060-4060-8060-606060606060\",\"uiPath\":\"Content/UI/SavePages.pxui\"}\n")
string(APPEND INPUT "{\"type\":\"shutdown\",${ENVELOPE},\"requestId\":\"shutdown-pages\",\"documentId\":\"\",\"revision\":0}\n")
file(WRITE "${WORK_DIR}/input.ndjson" "${INPUT}")

execute_process(
    COMMAND "${PREVIEW_HOST}"
    INPUT_FILE "${WORK_DIR}/input.ndjson"
    OUTPUT_VARIABLE OUTPUT
    ERROR_VARIABLE ERRORS
    RESULT_VARIABLE RESULT
    ENCODING UTF-8
    TIMEOUT 20
)
if(NOT RESULT EQUAL 0)
    message(FATAL_ERROR "PreviewHost save pages fixture failed (${RESULT}): ${ERRORS}")
endif()

string(REPLACE "\r\n" "\n" OUTPUT "${OUTPUT}")
string(REGEX REPLACE "\n+$" "" OUTPUT "${OUTPUT}")
string(REPLACE "\n" ";" OUTPUT_LINES "${OUTPUT}")
set(APPLIED FALSE)
set(PREVIEWED FALSE)
foreach(LINE IN LISTS OUTPUT_LINES)
    string(JSON TYPE GET "${LINE}" type)
    string(JSON REQUEST_ID GET "${LINE}" requestId)
    if(TYPE STREQUAL "runtimeIrApplied" AND REQUEST_ID STREQUAL "apply-pages")
        set(APPLIED TRUE)
    elseif(TYPE STREQUAL "uiApplied" AND REQUEST_ID STREQUAL "preview-pages")
        set(PREVIEWED TRUE)
    elseif(REQUEST_ID STREQUAL "preview-pages" AND (TYPE STREQUAL "uiRejected" OR TYPE STREQUAL "error" OR
           (TYPE STREQUAL "output" AND LINE MATCHES "PXUI21")))
        message(FATAL_ERROR "The paged save screen was not previewed: ${LINE}\n${ERRORS}")
    elseif(TYPE STREQUAL "error")
        message(FATAL_ERROR "A save screen with page tabs did not load in the Preview Host: ${LINE}\n${ERRORS}")
    endif()
endforeach()
if(NOT PREVIEWED)
    message(FATAL_ERROR "The paged save screen was not previewed: ${OUTPUT}\n${ERRORS}")
endif()
if(NOT APPLIED)
    message(FATAL_ERROR "The project with a paged save screen was not applied: ${OUTPUT}\n${ERRORS}")
endif()
