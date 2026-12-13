# Writes OUTPUT, a header with the code of each of the SHADERS (a ;-list of
# files) as a string: sphorex::viewer::shaders::<name>_<extension>, so that
# faces.vert becomes shaders::faces_vert. Run with cmake -P.

set(code "// Generated from viewer/shaders by viewer/cmake/embed_shaders.cmake: do not edit.\n")
string(APPEND code "#pragma once\n\nnamespace sphorex::viewer::shaders {\n")
foreach(shader IN LISTS SHADERS)
    get_filename_component(name "${shader}" NAME)
    string(MAKE_C_IDENTIFIER "${name}" identifier)
    file(READ "${shader}" source)
    string(FIND "${source}" ")glsl\"" clash)
    if(NOT clash EQUAL -1)
        message(FATAL_ERROR "${shader} holds the end of a raw string, )glsl\"")
    endif()
    string(APPEND code "\ninline constexpr const char* ${identifier} = R\"glsl(${source})glsl\";\n")
endforeach()
string(APPEND code "\n}  // namespace sphorex::viewer::shaders\n")

# Only rewritten when it changes, so that what includes it is not rebuilt for nothing.
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" previous)
endif()
if(NOT code STREQUAL previous)
    file(WRITE "${OUTPUT}" "${code}")
endif()
