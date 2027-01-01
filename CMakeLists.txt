cmake_minimum_required(VERSION 3.20)

project(Sphorex
    VERSION 0.1.0
    DESCRIPTION "Spherical voxel engine built on spherical quads and radial shells"
    LANGUAGES CXX)

# BUILD_TESTING (ON by default) is defined by include(CTest); it only applies
# when Sphorex is the top-level project, not when used as a subproject.
if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
    include(tests/discover_tests.cmake)  # sphorex_discover_tests()
endif()
option(SPHOREX_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
option(SPHOREX_BUILD_VIEWER "Build the interactive raylib viewer (viewer/)" OFF)
set(SPHOREX_VIEWER_EXTENSION "" CACHE STRING "C++ file with the viewer's own planet (docs/extending.md)")
option(SPHOREX_FETCH_RAYLIB "Download raylib with FetchContent if it is not installed" ON)
set(SPHOREX_RAYLIB_TAG "5.5" CACHE STRING "raylib git tag fetched for the viewer")

# The core, in three layers, each on top of those before it.
add_library(sphorex
    # Base: geometry, hashing, indices, progress and threads.
    src/sphorex/math_geo.cpp
    src/sphorex/work_pool.cpp
    # Grid: the sphere's quads, its columns and what an eye sees of them.
    src/sphorex/cell_id.cpp
    src/sphorex/grid.cpp
    src/sphorex/sphere_field.cpp
    src/sphorex/view.cpp
    # Deep: the ball of cells of a metre, its chunks, their choice and meshes.
    src/sphorex/ball_layout.cpp
    src/sphorex/deep_ball.cpp
    src/sphorex/quad_grid.cpp
    src/sphorex/deep_mesh.cpp
    src/sphorex/deep_ray.cpp
    src/sphorex/deep_view.cpp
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
#
# sphorex_add_module(<name> SOURCES <files> DEPENDS <targets> [THREADS] [VECTORIZED])
# adds the library sphorex_<name>, also sphorex::<name>, on top of DEPENDS
# (public). THREADS: it works on several threads. VECTORIZED: GCC turns the
# choices of its loops into vector ones only if told that nobody traps
# floating-point exceptions (Clang takes it for granted); the results are the
# same. See src/sphorex/simd.hpp.
set(SPHOREX_MODULES "")
function(sphorex_add_module name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "THREADS;VECTORIZED" "" "SOURCES;DEPENDS")
    set(target sphorex_${name})
    add_library(${target} ${arg_SOURCES})
    add_library(sphorex::${name} ALIAS ${target})
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF EXPORT_NAME ${name})
    set(private $<BUILD_INTERFACE:sphorex_warnings>)
    if(arg_THREADS)
        list(PREPEND private Threads::Threads)
    endif()
    target_link_libraries(${target} PUBLIC ${arg_DEPENDS} PRIVATE ${private})
    if(arg_VECTORIZED)
        target_compile_options(${target} PRIVATE $<$<CXX_COMPILER_ID:GNU>:-fno-trapping-math>)
    endif()
    set(SPHOREX_MODULES ${SPHOREX_MODULES} ${target} PARENT_SCOPE)
endfunction()

# Terrain: noise, tectonic plates, relief and sea as columns of cells.
sphorex_add_module(terrain THREADS VECTORIZED DEPENDS sphorex SOURCES
    src/sphorex/terrain/cell_bond.cpp
    src/sphorex/terrain/cell_bear.cpp
    src/sphorex/terrain/cell_blast.cpp
    src/sphorex/terrain/cell_blow.cpp
    src/sphorex/terrain/cell_body.cpp
    src/sphorex/terrain/cell_break.cpp
    src/sphorex/terrain/cell_cells.cpp
    src/sphorex/terrain/cell_fall.cpp
    src/sphorex/terrain/cell_fly.cpp
    src/sphorex/terrain/cell_loose.cpp
    src/sphorex/terrain/cell_rough.cpp
    src/sphorex/terrain/cell_pieces.cpp
    src/sphorex/terrain/cell_tip.cpp
    src/sphorex/terrain/cell_turn.cpp
    src/sphorex/terrain/chunk_store.cpp
    src/sphorex/terrain/cover_layer.cpp
    src/sphorex/terrain/deep_edits.cpp
    src/sphorex/terrain/deep_caves.cpp
    src/sphorex/terrain/deep_geology.cpp
    src/sphorex/terrain/deep_material.cpp
    src/sphorex/terrain/sea_ice.cpp
    src/sphorex/terrain/deep_relief.cpp
    src/sphorex/terrain/deep_terrain.cpp
    src/sphorex/terrain/deep_valleys.cpp
    src/sphorex/terrain/deep_waters.cpp
    src/sphorex/terrain/known_terrain.cpp
    src/sphorex/terrain/memory_limits.cpp
    src/sphorex/terrain/water_flow.cpp
    src/sphorex/terrain/noise.cpp
    src/sphorex/terrain/tectonics.cpp
    src/sphorex/terrain/column_planet.cpp)

# Star: the star seen from the planet, its orbit, its spin, their slow cycles and the moon.
sphorex_add_module(star DEPENDS sphorex SOURCES
    src/sphorex/star/moon.cpp
    src/sphorex/star/orbital_cycles.cpp
    src/sphorex/star/star_system.cpp)

# Climate: the temperatures, the winds and the precipitation of the terrain under its star.
sphorex_add_module(climate THREADS VECTORIZED DEPENDS sphorex_terrain sphorex_star SOURCES
    src/sphorex/climate/climate.cpp
    src/sphorex/climate/climate_map.cpp
    src/sphorex/climate/climate_map_ocean.cpp
    src/sphorex/climate/climate_map_solver.cpp
    src/sphorex/climate/precipitation.cpp
    src/sphorex/climate/precipitation_water.cpp
    src/sphorex/climate/precipitation_wind.cpp
    src/sphorex/climate/surface_climate.cpp
    src/sphorex/climate/yearly_field.cpp)

# Clouds: the clouds of the climate, and the climate solved under them.
sphorex_add_module(clouds THREADS VECTORIZED DEPENDS sphorex_climate SOURCES
    src/sphorex/clouds/cloud_genera.cpp
    src/sphorex/clouds/clouds.cpp
    src/sphorex/clouds/clouds_storms.cpp
    src/sphorex/clouds/cloudy_climate.cpp)

# Surface: what the cloudy climate leaves on the ground: rivers and lakes, ice
# sheets and biomes.
sphorex_add_module(surface THREADS VECTORIZED DEPENDS sphorex_clouds SOURCES
    src/sphorex/surface/biomes.cpp
    src/sphorex/surface/drainage.cpp
    src/sphorex/surface/glaciation.cpp
    src/sphorex/surface/rivers.cpp)

# Whole planets: their parameters, every model in order and what each cell holds.
sphorex_add_module(procgen THREADS DEPENDS sphorex_surface SOURCES
    src/sphorex/procgen/deep_climate.cpp
    src/sphorex/procgen/deep_parameters.cpp
    src/sphorex/procgen/deep_planet.cpp
    src/sphorex/procgen/deep_rivers.cpp
    src/sphorex/procgen/deep_surface.cpp
    src/sphorex/procgen/ground_cover.cpp
    src/sphorex/procgen/ground_pieces.cpp
    src/sphorex/procgen/low_designs.cpp
    src/sphorex/procgen/named_values.cpp
    src/sphorex/procgen/parameters.cpp
    src/sphorex/procgen/piece_catalogue.cpp
    src/sphorex/procgen/piece_cells.cpp
    src/sphorex/procgen/piece_modelling.cpp
    src/sphorex/procgen/piece_models.cpp
    src/sphorex/procgen/planet_models.cpp
    src/sphorex/procgen/tree_ages.cpp
    src/sphorex/procgen/tree_designs.cpp)

if(BUILD_TESTING AND PROJECT_IS_TOP_LEVEL)
    add_subdirectory(tests)
    add_subdirectory(examples)
endif()

# Where things are installed (the viewer's install rule needs it too).
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

if(SPHOREX_BUILD_VIEWER)
    add_subdirectory(viewer)
endif()

# Installation: library, headers, license files and a CMake package so that
# consumers can use find_package(Sphorex) + target_link_libraries(... sphorex::sphorex).
set(SPHOREX_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/Sphorex)

install(TARGETS sphorex ${SPHOREX_MODULES} EXPORT SphorexTargets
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
