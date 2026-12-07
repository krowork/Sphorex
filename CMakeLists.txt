cmake_minimum_required(VERSION 3.20)

project(Sphorex
    VERSION 0.1.0
    DESCRIPTION "Motor de voxels esféricos basado en triángulos esféricos y capas radiales"
    LANGUAGES CXX)

# BUILD_TESTING (ON por defecto) lo define include(CTest); sólo se activa
# cuando Sphorex es el proyecto principal, no cuando se usa como subproyecto.
if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
endif()
option(SPHOREX_BUILD_EXAMPLES "Compilar los programas de ejemplo" ${PROJECT_IS_TOP_LEVEL})
option(SPHOREX_WARNINGS_AS_ERRORS "Tratar los warnings como errores" OFF)

add_library(sphorex
    src/sphorex/cell_id.cpp
    src/sphorex/grid.cpp
    src/sphorex/math_geo.cpp
    src/sphorex/mesh_builder.cpp
)
add_library(sphorex::sphorex ALIAS sphorex)

target_include_directories(sphorex PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_features(sphorex PUBLIC cxx_std_20)
set_target_properties(sphorex PROPERTIES CXX_EXTENSIONS OFF)

# Warnings estrictos, sólo para los objetivos de este proyecto.
add_library(sphorex_warnings INTERFACE)
if(MSVC)
    target_compile_options(sphorex_warnings INTERFACE /W4 /permissive-)
    if(SPHOREX_WARNINGS_AS_ERRORS)
        target_compile_options(sphorex_warnings INTERFACE /WX)
    endif()
else()
    target_compile_options(sphorex_warnings INTERFACE
        -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion)
    if(SPHOREX_WARNINGS_AS_ERRORS)
        target_compile_options(sphorex_warnings INTERFACE -Werror)
    endif()
endif()
target_link_libraries(sphorex PRIVATE $<BUILD_INTERFACE:sphorex_warnings>)

if(BUILD_TESTING AND PROJECT_IS_TOP_LEVEL)
    add_subdirectory(tests)
endif()

if(SPHOREX_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

include(GNUInstallDirs)
install(TARGETS sphorex EXPORT SphorexTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT SphorexTargets NAMESPACE sphorex:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Sphorex)
