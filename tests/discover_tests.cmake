# One ctest test per TEST_CASE of a test program built on tests/test_main.cpp.
#
# Included by the project, it defines sphorex_discover_tests(target): after
# each build of `target` its tests are listed (`target --list`) and every one
# is added to ctest as <target>.<name>, run alone (`target --only name`).
# Run as a script (cmake -P), it writes that list: the part done after a build.

if(CMAKE_SCRIPT_MODE_FILE)
    # -D PROGRAM=<the test program> -D TARGET=<its target> -D OUTPUT=<the file to write>
    execute_process(COMMAND "${PROGRAM}" --list
        OUTPUT_VARIABLE names RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${PROGRAM} --list failed: ${result}")
    endif()
    string(REPLACE "\n" ";" names "${names}")
    set(content "")
    foreach(name IN LISTS names)
        if(name STREQUAL "")
            continue()
        endif()
        string(APPEND content
            "add_test([==[${TARGET}.${name}]==] [==[${PROGRAM}]==] --only [==[${name}]==])\n"
            "set_tests_properties([==[${TARGET}.${name}]==] PROPERTIES LABELS [==[${TARGET}]==])\n")
    endforeach()
    file(WRITE "${OUTPUT}.new" "${content}")
    file(COPY_FILE "${OUTPUT}.new" "${OUTPUT}" ONLY_IF_DIFFERENT)
    file(REMOVE "${OUTPUT}.new")
    return()
endif()

set(SPHOREX_DISCOVER_TESTS_SCRIPT "${CMAKE_CURRENT_LIST_FILE}")

function(sphorex_discover_tests target)
    set(list_file "${CMAKE_CURRENT_BINARY_DIR}/${target}_list.cmake")
    set(include_file "${CMAKE_CURRENT_BINARY_DIR}/${target}_include.cmake")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -D "PROGRAM=$<TARGET_FILE:${target}>" -D "TARGET=${target}"
                -D "OUTPUT=${list_file}" -P "${SPHOREX_DISCOVER_TESTS_SCRIPT}"
        BYPRODUCTS "${list_file}"
        COMMENT "Listing the tests of ${target}"
        VERBATIM)
    # ctest reads the list once the program is built; until then it says so.
    file(WRITE "${include_file}"
        "if(EXISTS [==[${list_file}]==])\n"
        "    include([==[${list_file}]==])\n"
        "else()\n"
        "    add_test([==[${target}_NOT_BUILT]==] [==[${target}_NOT_BUILT]==])\n"
        "endif()\n")
    set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${include_file}")
endfunction()
