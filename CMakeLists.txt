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
# The meshes, the terrain, the climate and the cells of a planet are worked out
# on several threads.
find_package(Threads REQUIRED)
target_link_libraries(sphorex PRIVATE Threads::Threads $<BUILD_INTERFACE:sphorex_warnings>)

# Planets, in six libraries apart from the geometric core: the terrain and the
# star, which know nothing of each other, the climate on top of both, the
# clouds on the climate, the surface on the clouds, and procgen on top of all.

# Terrain: noise, tectonic plates, relief and sea as columns of cells.
add_library(sphorex_terrain
    src/sphorex/terrain/noise.cpp
    src/sphorex/terrain/tectonics.cpp
    src/sphorex/terrain/voxel_planet.cpp
)
target_link_libraries(sphorex_terrain
    PUBLIC sphorex
    PRIVATE Threads::Threads $<BUILD_INTERFACE:sphorex_warnings>)

# Star: the star seen from the planet, its orbit, its spin, their slow cycles and the moon.
add_library(sphorex_star
    src/sphorex/star/moon.cpp
    src/sphorex/star/orbital_cycles.cpp
    src/sphorex/star/star_system.cpp
)
target_link_libraries(sphorex_star
    PUBLIC sphorex
    PRIVATE $<BUILD_INTERFACE:sphorex_warnings>)

# Climate: the temperatures, the winds and the precipitation of the terrain under its star.
add_library(sphorex_climate
    src/sphorex/climate/climate.cpp
    src/sphorex/climate/climate_map.cpp
    src/sphorex/climate/climate_map_solver.cpp
    src/sphorex/climate/precipitation.cpp
    src/sphorex/climate/precipitation_water.cpp
    src/sphorex/climate/precipitation_wind.cpp
    src/sphorex/climate/yearly_field.cpp
)
target_link_libraries(sphorex_climate
    PUBLIC sphorex_terrain sphorex_star
    PRIVATE Threads::Threads $<BUILD_INTERFACE:sphorex_warnings>)

# Clouds: the clouds of the climate, and the climate solved under them.
add_library(sphorex_clouds
    src/sphorex/clouds/clouds.cpp
    src/sphorex/clouds/clouds_storms.cpp
    src/sphorex/clouds/cloudy_climate.cpp
)
target_link_libraries(sphorex_clouds
    PUBLIC sphorex_climate
    PRIVATE Threads::Threads $<BUILD_INTERFACE:sphorex_warnings>)

# Surface: what the cloudy climate leaves on the ground: rivers and lakes, ice
# sheets and biomes.
add_library(sphorex_surface
    src/sphorex/surface/biomes.cpp
    src/sphorex/surface/glaciation.cpp
    src/sphorex/surface/rivers.cpp
)
target_link_libraries(sphorex_surface
    PUBLIC sphorex_clouds
    PRIVATE Threads::Threads $<BUILD_INTERFACE:sphorex_warnings>)

# GCC turns the choices of a loop into vector ones only if told that nobody
# traps floating-point exceptions (Clang takes it for granted). The results are
# the same. See src/sphorex/simd.hpp.
foreach(module climate clouds surface)
    target_compile_options(sphorex_${module} PRIVATE $<$<CXX_COMPILER_ID:GNU>:-fno-trapping-math>)
endforeach()

# Whole planets: their parameters, every model in order and what each cell holds.
add_library(sphorex_procgen
    src/sphorex/procgen/parameters.cpp
    src/sphorex/procgen/planet_cells.cpp
    src/sphorex/procgen/planet_models.cpp
)
target_link_libraries(sphorex_procgen
    PUBLIC sphorex_surface
    PRIVATE Threads::Threads $<BUILD_INTERFACE:sphorex_warnings>)

foreach(module terrain star climate clouds surface procgen)
    add_library(sphorex::${module} ALIAS sphorex_${module})
    set_target_properties(sphorex_${module} PROPERTIES CXX_EXTENSIONS OFF EXPORT_NAME ${module})
endforeach()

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

install(TARGETS sphorex sphorex_terrain sphorex_star sphorex_climate sphorex_clouds sphorex_surface sphorex_procgen EXPORT SphorexTargets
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
