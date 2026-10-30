# Test suites: many test programs in one executable.
#
# Each PrismatiX test is a program of its own (a `main` that runs its checks and
# returns non-zero on failure). Linking ~40 of them separately repeats a
# 40-76 second link of the whole static Runtime for every one. A suite links
# them once: every test source keeps its own `main`, renamed at compile time
# (-Dmain=PxTestMain_<id> on that source only; no source file changes), and a
# generated `main` picks one by argv[1] and runs it with the remaining
# arguments:
#
#     PrismatiXUnitTests <id> [arguments...]     run one test program
#     PrismatiXUnitTests --list                  print the ids
#
# Every ctest entry still runs one test program in a process of its own, so a
# crash, a leaked global or an environment change cannot reach another test,
# and the entry's name, labels, timeout and arguments are what they were.
#
#   prismatix_add_test_suite(<target> [LINK <libraries>...])
#   prismatix_suite_add_test(<target>
#       ID <id> SOURCE <file> NAME <ctest name> LABELS <label;...>
#       [DEFINITIONS <definition>...]   # compile definitions of that source only
#       [ARGS <argument>...]            # command line after the id
#       [DEPENDS <target>...])          # built before the suite
#   prismatix_finish_test_suite(<target>)   # writes the generated main

function(prismatix_add_test_suite target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "LINK")
    # The generated main goes in at finish; the target needs a source now.
    add_executable(${target} "${CMAKE_CURRENT_BINARY_DIR}/test-suites/${target}_main.cpp")
    if(ARG_LINK)
        target_link_libraries(${target} PRIVATE ${ARG_LINK})
    endif()
    set_property(GLOBAL PROPERTY PRISMATIX_SUITE_${target}_IDS "")
    prismatix_configure_target(${target})
endfunction()

function(prismatix_suite_add_test target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "ID;SOURCE;NAME;LABELS" "DEFINITIONS;ARGS;DEPENDS")
    if(NOT ARG_ID MATCHES "^[A-Za-z0-9_]+$")
        message(FATAL_ERROR "Test id '${ARG_ID}' must be a C identifier fragment")
    endif()
    get_property(_ids GLOBAL PROPERTY PRISMATIX_SUITE_${target}_IDS)
    if(ARG_ID IN_LIST _ids)
        message(FATAL_ERROR "Test suite ${target} already has a test with id ${ARG_ID}")
    endif()
    set_property(GLOBAL APPEND PROPERTY PRISMATIX_SUITE_${target}_IDS "${ARG_ID}")

    get_filename_component(_source "${ARG_SOURCE}" ABSOLUTE)
    # How the test program declares main decides how the generated main declares and
    # calls it; the declaration must match exactly, and MSVC mangles `char* argv[]`
    # and `char** argv` differently.
    #   0: main()   1: main(int, char** argv)   2: main(int, char* argv[])
    file(READ "${_source}" _text)
    if(_text MATCHES [[int +main *\( *(void)? *\)]])
        set(_takes_arguments 0)
    elseif(_text MATCHES [[int +main *\([^)]*\[ *\] *\)]])
        set(_takes_arguments 2)
    elseif(_text MATCHES [[int +main *\([^,)]+, *(const +)?char *\*\* *[A-Za-z_]+ *\)]])
        set(_takes_arguments 1)
    else()
        message(FATAL_ERROR "${ARG_SOURCE}: cannot run its main as test ${ARG_ID}; expected "
            "`int main()`, `int main(int, char** argv)` or `int main(int, char* argv[])`")
    endif()
    set_property(GLOBAL PROPERTY PRISMATIX_SUITE_${target}_${ARG_ID}_ARGUMENTS ${_takes_arguments})
    # The source is deliberately not a configure dependency: editing a test must not
    # re-run CMake. Changing the signature of a test's main is rare, and the generated
    # dispatcher then fails to link (reconfigure to refresh it).

    target_sources(${target} PRIVATE "${_source}")
    set_property(SOURCE "${_source}" APPEND PROPERTY COMPILE_DEFINITIONS
        "main=PxTestMain_${ARG_ID}" ${ARG_DEFINITIONS})
    if(ARG_DEPENDS)
        add_dependencies(${target} ${ARG_DEPENDS})
    endif()

    add_test(NAME "${ARG_NAME}" COMMAND ${target} ${ARG_ID} ${ARG_ARGS})
    set_tests_properties("${ARG_NAME}" PROPERTIES LABELS "${ARG_LABELS}")
endfunction()

function(prismatix_finish_test_suite target)
    get_property(_ids GLOBAL PROPERTY PRISMATIX_SUITE_${target}_IDS)
    set(_declarations "")
    set(_dispatch "")
    set(_list "")
    foreach(_id IN LISTS _ids)
        get_property(_takes_arguments GLOBAL PROPERTY PRISMATIX_SUITE_${target}_${_id}_ARGUMENTS)
        if(_takes_arguments)
            if(_takes_arguments EQUAL 2)
                string(APPEND _declarations "int PxTestMain_${_id}(int, char*[]);\n")
            else()
                string(APPEND _declarations "int PxTestMain_${_id}(int, char**);\n")
            endif()
            string(APPEND _dispatch
                "    if (std::strcmp(id, \"${_id}\") == 0) return PxTestMain_${_id}(argumentCount, arguments.data());\n")
        else()
            string(APPEND _declarations "int PxTestMain_${_id}();\n")
            string(APPEND _dispatch
                "    if (std::strcmp(id, \"${_id}\") == 0) return PxTestMain_${_id}();\n")
        endif()
        string(APPEND _list "        \"${_id}\",\n")
    endforeach()
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/test-suites/${target}_main.cpp" CONTENT
"// Generated by cmake/PrismatiXTestSuites.cmake: runs one test program of ${target}.
#include <cstdio>
#include <cstring>
#include <vector>

${_declarations}
int main(int argc, char** argv) {
    static const char* const kIds[] = {
${_list}    };
    if (argc >= 2 && std::strcmp(argv[1], \"--list\") == 0) {
        for (const char* id : kIds) std::printf(\"%s\\n\", id);
        return 0;
    }
    if (argc < 2) {
        std::fprintf(stderr, \"usage: ${target} <test> [arguments...] | --list\\n\");
        return 2;
    }
    const char* id = argv[1];
    // The test program sees its own command line: argv[0], then what follows the id.
    std::vector<char*> arguments;
    arguments.push_back(argv[0]);
    for (int index = 2; index < argc; ++index) arguments.push_back(argv[index]);
    arguments.push_back(nullptr);
    const int argumentCount = static_cast<int>(arguments.size()) - 1;
    (void)argumentCount;
${_dispatch}    std::fprintf(stderr, \"${target}: no test named '%s' (try --list)\\n\", id);
    return 2;
}
")
endfunction()
