cmake_minimum_required(VERSION 3.20)

project(Sphorex
    VERSION 0.1.0
    DESCRIPTION "Spherical voxel engine built on spherical triangles and radial shells"
    LANGUAGES CXX)

# BUILD_TESTING (ON by default) is defined by include(CTest); it only applies
# when Sphorex is the top-level project, not when used as a subproject.
if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
endif()
option(SPHOREX_BUILD_EXAMPLES "Build the example programs" ${PROJECT_IS_TOP_LEVEL})
option(SPHOREX_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
option(SPHOREX_BUILD_VIEWER "Build the interactive raylib viewer (viewer/)" OFF)
option(SPHOREX_FETCH_RAYLIB "Download raylib with FetchContent if it is not installed" ON)
set(SPHOREX_RAYLIB_TAG "5.5" CACHE STRING "raylib git tag fetched for the viewer")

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

# Strict warnings, only for this project's targets.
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

# Procedural generation (tectonic planets). Kept apart from the geometric core.
add_library(sphorex_procgen
    src/sphorex/procgen/climate.cpp
    src/sphorex/procgen/climate_map.cpp
    src/sphorex/procgen/clouds.cpp
    src/sphorex/procgen/cloudy_climate.cpp
    src/sphorex/procgen/glaciation.cpp
    src/sphorex/procgen/noise.cpp
    src/sphorex/procgen/parameters.cpp
    src/sphorex/procgen/planet_cells.cpp
    src/sphorex/procgen/planet_models.cpp
    src/sphorex/procgen/precipitation.cpp
    src/sphorex/procgen/precipitation_water.cpp
    src/sphorex/procgen/precipitation_wind.cpp
    src/sphorex/procgen/rivers.cpp
    src/sphorex/procgen/star_system.cpp
    src/sphorex/procgen/tectonics.cpp
    src/sphorex/procgen/voxel_planet.cpp
)
add_library(sphorex::procgen ALIAS sphorex_procgen)
set_target_properties(sphorex_procgen PROPERTIES CXX_EXTENSIONS OFF EXPORT_NAME procgen)
# The climate and the water cycle step their cells on several threads.
find_package(Threads REQUIRED)
target_link_libraries(sphorex_procgen
    PUBLIC sphorex
    PRIVATE Threads::Threads $<BUILD_INTERFACE:sphorex_warnings>)

if(BUILD_TESTING AND PROJECT_IS_TOP_LEVEL)
    add_subdirectory(tests)
endif()

if(SPHOREX_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

# Installation (GNUInstallDirs is also needed by the viewer's install rule).
include(GNUInstallDirs)

if(SPHOREX_BUILD_VIEWER)
    add_subdirectory(viewer)
endif()

# Installation: library, headers, license files and a CMake package so that
# consumers can use find_package(Sphorex) + target_link_libraries(... sphorex::sphorex).
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(SPHOREX_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/Sphorex)

install(TARGETS sphorex sphorex_procgen EXPORT SphorexTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES LICENSE NOTICE DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(EXPORT SphorexTargets
    FILE SphorexTargets.cmake
    NAMESPACE sphorex::
    DESTINATION ${SPHOREX_CMAKE_DIR})
# The package finds what the libraries link to (Threads), then their targets.
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/SphorexConfig.cmake
    "include(CMakeFindDependencyMacro)\n"
    "find_dependency(Threads)\n"
    "include(\"\${CMAKE_CURRENT_LIST_DIR}/SphorexTargets.cmake\")\n")
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/SphorexConfig.cmake
    DESTINATION ${SPHOREX_CMAKE_DIR})

write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/SphorexConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/SphorexConfigVersion.cmake
    DESTINATION ${SPHOREX_CMAKE_DIR})
