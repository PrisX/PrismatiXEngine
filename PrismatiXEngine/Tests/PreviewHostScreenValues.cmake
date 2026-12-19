if(NOT DEFINED PREVIEW_HOST OR NOT EXISTS "${PREVIEW_HOST}")
    message(FATAL_ERROR "PreviewHost executable is missing")
endif()
if(NOT DEFINED FIXTURE_ROOT OR NOT EXISTS "${FIXTURE_ROOT}/project.pxproject")
    message(FATAL_ERROR "PreviewHost fixture is missing")
endif()
if(NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "PreviewHost screen values work directory is missing")
endif()

# A screen previewed on its own (applyUiScene) binds Story variables
# (vars.<name>.text) and extension data (ext.*) as in the game: the screen
# loads (it used to be rejected for paths only the HUD had), sample data
# fills what no Story run or extension gave, and samples it cannot use come
# back as sampleDiagnostics.
set(root "${WORK_DIR}/project")
file(REMOVE_RECURSE "${root}")
file(COPY "${FIXTURE_ROOT}/" DESTINATION "${root}")
file(READ "${root}/Content/UI/ComponentScene.pxui" SCENE)
string(REGEX REPLACE "\"bindings\": {},([ \t\r\n]*\"id\": \"69696969)" "\"bindings\": {\"visible\": {\"path\": \"ext.demo.shown\"}},\\1" SCENE "${SCENE}")
string(REGEX REPLACE "\"bindings\": {},([ \t\r\n]*\"componentSlot\")" "\"bindings\": {\"text\": {\"path\": \"vars.affinity.text\"}},\\1" SCENE "${SCENE}")
foreach(BOUND "ext.demo.shown" "vars.affinity.text")
    string(FIND "${SCENE}" "${BOUND}" BOUND_AT)
    if(BOUND_AT EQUAL -1)
        message(FATAL_ERROR "The fixture scene changed: no place to bind ${BOUND}")
    endif()
endforeach()
file(WRITE "${root}/Content/UI/ScreenValues.pxui" "${SCENE}")

file(TO_CMAKE_PATH "${WORK_DIR}" WORK_ROOT)
set(ENVELOPE "\"protocol\":\"PrismatiXPreviewProtocol\",\"schemaRevision\":1,\"protocolVersion\":1,\"sessionId\":\"screen-values-session\"")
set(SAMPLE "{\"format\":\"PrismatiXUiSampleData\",\"version\":1,\"variables\":{\"affinity\":42,\"ghost\":1},\"data\":{\"ext.demo.shown\":true}}")
set(INPUT "{\"type\":\"hello\",${ENVELOPE},\"requestId\":\"hello-values\",\"documentId\":\"\",\"revision\":0}\n")
# No Story has run yet: the sample's values show.
string(APPEND INPUT "{\"type\":\"applyUiScene\",${ENVELOPE},\"requestId\":\"preview-values\",\"documentId\":\"60606060-6060-4060-8060-606060606060\",\"revision\":7,\"projectRoot\":\"${WORK_ROOT}/project\",\"sceneId\":\"60606060-6060-4060-8060-606060606060\",\"uiPath\":\"Content/UI/ScreenValues.pxui\",\"sampleData\":${SAMPLE}}\n")
string(APPEND INPUT "{\"type\":\"shutdown\",${ENVELOPE},\"requestId\":\"shutdown-values\",\"documentId\":\"\",\"revision\":0}\n")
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
    message(FATAL_ERROR "PreviewHost screen values fixture failed (${RESULT}): ${ERRORS}")
endif()

string(REPLACE "\r\n" "\n" OUTPUT "${OUTPUT}")
string(REGEX REPLACE "\n+$" "" OUTPUT "${OUTPUT}")
string(REPLACE "\n" ";" OUTPUT_LINES "${OUTPUT}")
set(PREVIEWED FALSE)
foreach(LINE IN LISTS OUTPUT_LINES)
    string(JSON TYPE GET "${LINE}" type)
    string(JSON REQUEST_ID GET "${LINE}" requestId)
    if(TYPE STREQUAL "uiApplied" AND REQUEST_ID STREQUAL "preview-values")
        set(PREVIEWED TRUE)
        string(JSON PROBLEMS LENGTH "${LINE}" sampleDiagnostics)
        if(NOT PROBLEMS EQUAL 1)
            message(FATAL_ERROR "Expected one unusable sample (ghost): ${LINE}")
        endif()
        string(JSON CODE GET "${LINE}" sampleDiagnostics 0 code)
        string(JSON PROPERTY GET "${LINE}" sampleDiagnostics 0 source property)
        if(NOT CODE STREQUAL "PXPREVIEW-SAMPLE-005" OR NOT PROPERTY STREQUAL "variables.ghost")
            message(FATAL_ERROR "The undeclared sample variable is not the one reported: ${LINE}")
        endif()
    elseif(REQUEST_ID STREQUAL "preview-values" AND (TYPE STREQUAL "uiRejected" OR TYPE STREQUAL "error"))
        message(FATAL_ERROR "A screen bound to Story variables and extension data was not previewed: ${LINE}\n${ERRORS}")
    endif()
endforeach()
if(NOT PREVIEWED)
    message(FATAL_ERROR "The screen was not previewed: ${OUTPUT}\n${ERRORS}")
endif()
