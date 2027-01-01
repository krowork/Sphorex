# Sphorex Viewer — optional interactive raylib tool. The core library never
# depends on it: only this directory links against raylib.

# What needs no window: the world, its camera, its clouds and weather, the
# options and the parameters. Pure C++ (Sphorex + standard library),
# testable without a window. It works on other threads.
find_package(Threads REQUIRED)
add_library(sphorex_viewer_scene STATIC
    src/scene/atmosphere.cpp
    src/scene/calendar.cpp
    src/scene/blast_looks.cpp
    src/scene/cell_outline.cpp
    src/scene/deep_camera.cpp
    src/scene/deep_changes.cpp
    src/scene/deep_clouds.cpp
    src/scene/deep_controls.cpp
    src/scene/deep_eye.cpp
    src/scene/deep_heaps.cpp
    src/scene/deep_maps.cpp
    src/scene/deep_record.cpp
    src/scene/deep_samples.cpp
    src/scene/deep_weather.cpp
    src/scene/chunk_drawing.cpp
    src/scene/deep_world.cpp
    src/scene/extension.cpp
    src/scene/falling_cells.cpp
    src/scene/frame_pace.cpp
    src/scene/gpu_choice.cpp
    src/scene/material_textures.cpp
    src/scene/mesh_residency.cpp
    src/scene/minimap.cpp
    src/scene/options.cpp
    src/scene/parameter_file.cpp
    src/scene/planet_seasons.cpp
    src/scene/range_allocator.cpp
    src/scene/cell_tones.cpp
    src/scene/seasons.cpp
    src/scene/sound_synth.cpp
    src/scene/soundscape.cpp
    src/scene/step_recordings.cpp
    src/scene/theme.cpp)
target_include_directories(sphorex_viewer_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(sphorex_viewer_scene
    PUBLIC sphorex::sphorex sphorex::procgen Threads::Threads
    PRIVATE sphorex_warnings)

# raylib: use an installed package if there is one, otherwise download the
# pinned release with FetchContent.
find_package(raylib 5.5 QUIET)
if(NOT raylib_FOUND)
    if(NOT SPHOREX_FETCH_RAYLIB)
        message(FATAL_ERROR
            "raylib 5.5 was not found. Install it, point CMAKE_PREFIX_PATH at it, "
            "or configure with -DSPHOREX_FETCH_RAYLIB=ON to download it.")
    endif()
    message(STATUS "Sphorex viewer: fetching raylib ${SPHOREX_RAYLIB_TAG}")
    include(FetchContent)
    set(BUILD_EXAMPLES OFF CACHE BOOL "Build the raylib examples" FORCE)
    set(BUILD_GAMES OFF CACHE BOOL "Build the raylib example games" FORCE)
    set(CUSTOMIZE_BUILD OFF CACHE BOOL "Customize the raylib build" FORCE)
    set(raylib_declare_args
        GIT_REPOSITORY https://github.com/raysan5/raylib.git
        GIT_TAG ${SPHOREX_RAYLIB_TAG}
        GIT_SHALLOW TRUE)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.25)
        # Treat raylib headers as system headers: our strict warnings stay ours.
        list(APPEND raylib_declare_args SYSTEM)
    endif()
    FetchContent_Declare(raylib ${raylib_declare_args})
    FetchContent_MakeAvailable(raylib)
endif()

# raylib lacks a few calls of OpenGL: they are in gl_calls.cpp.
set(OpenGL_GL_PREFERENCE GLVND)
find_package(OpenGL REQUIRED)

# The palette and the panel: they need raylib but no window, so they can be
# tested too.
add_library(sphorex_viewer_ui STATIC src/ui/deep_palette.cpp src/ui/deep_panel.cpp src/ui/theme_picture.cpp)
target_link_libraries(sphorex_viewer_ui PUBLIC sphorex_viewer_scene raylib PRIVATE sphorex_warnings)

# The GLSL of the renderer, embedded in it as strings by a generated header.
set(viewer_shaders
    shaders/deep.frag shaders/deep.vert shaders/deep_sky.vert shaders/deep_air.glsl shaders/deep_background.frag
    shaders/deep_blur.frag shaders/deep_cloud_shadow.frag shaders/deep_cloud_soften.frag shaders/deep_depth.frag
    shaders/deep_puffs.frag
    shaders/deep_puffs.vert shaders/deep_rays.frag
    shaders/deep_rays_up.frag shaders/deep_shadows.glsl)
list(TRANSFORM viewer_shaders PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/)
set(viewer_shaders_header ${CMAKE_CURRENT_BINARY_DIR}/generated/shaders.hpp)
string(REPLACE ";" "$<SEMICOLON>" viewer_shaders_arg "${viewer_shaders}")
add_custom_command(
    OUTPUT ${viewer_shaders_header}
    COMMAND ${CMAKE_COMMAND} "-DSHADERS=${viewer_shaders_arg}" -DOUTPUT=${viewer_shaders_header}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake
    DEPENDS ${viewer_shaders} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake
    COMMENT "Embedding the viewer's shaders"
    VERBATIM)

# The planet of one's own it shows (scene/extension.hpp), its file from the
# project's folder; by default, none.
set(viewer_extension src/app/no_extension.cpp)
if(SPHOREX_VIEWER_EXTENSION)
    get_filename_component(viewer_extension "${SPHOREX_VIEWER_EXTENSION}" ABSOLUTE BASE_DIR ${PROJECT_SOURCE_DIR})
endif()

add_executable(sphorex_viewer
    ${viewer_shaders_header}
    ${viewer_extension}
    src/app/cell_tools.cpp
    src/app/deep_app.cpp
    src/app/deep_hud.cpp
    src/app/deep_loading.cpp
    src/app/deep_remake.cpp
    src/app/deep_runs.cpp
    src/app/deep_sound.cpp
    src/app/deep_timers.cpp
    src/app/main.cpp
    src/app/music.cpp
    src/app/sounds.cpp
    src/render/chunk_cut.cpp
    src/render/deep_background.cpp
    src/render/deep_blur.cpp
    src/render/deep_cloud_shadow.cpp
    src/render/deep_light.cpp
    src/render/deep_maps_draw.cpp
    src/render/deep_puffs.cpp
    src/render/deep_rays.cpp
    src/render/deep_renderer.cpp
    src/render/deep_seasons.cpp
    src/render/deep_sky_meshes.cpp
    src/render/deep_streaks.cpp
    src/render/deep_terrain_shadow.cpp
    src/render/deep_textures.cpp
    src/render/gl_calls.cpp
    src/render/gpu_mesh.cpp
    src/render/mesh_arena.cpp
    src/render/minimap_draw.cpp
    src/render/screenshot.cpp
    src/render/shader_program.cpp)
# Its files: the map of the stars, the themes. Found next to the program (installed), else here.
target_include_directories(sphorex_viewer PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_definitions(sphorex_viewer PRIVATE SPHOREX_VIEWER_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/assets")
target_link_libraries(sphorex_viewer PRIVATE sphorex_viewer_ui sphorex_viewer_scene raylib OpenGL::GL sphorex_warnings)
if(APPLE)
    target_link_libraries(sphorex_viewer PRIVATE "-framework IOKit" "-framework Cocoa" "-framework OpenGL")
endif()

install(TARGETS sphorex_viewer RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY assets/ DESTINATION ${CMAKE_INSTALL_BINDIR}/assets)

if(BUILD_TESTING AND PROJECT_IS_TOP_LEVEL)
    # With the test framework of the libraries.
    add_executable(sphorex_viewer_tests
        ${PROJECT_SOURCE_DIR}/tests/test_main.cpp
        ${PROJECT_SOURCE_DIR}/examples/viewer_mushrooms.cpp  # the extension they test
        tests/atmosphere_test.cpp
        tests/background_test.cpp
        tests/calendar_test.cpp
        tests/blast_looks_test.cpp
        tests/cell_outline_test.cpp
        tests/deep_controls_test.cpp
        tests/deep_eye_test.cpp
        tests/deep_maps_test.cpp
        tests/deep_palette_test.cpp
        tests/deep_panel_test.cpp
        tests/deep_record_test.cpp
        tests/deep_samples_test.cpp
        tests/deep_weather_test.cpp
        tests/chunk_drawing_test.cpp
        tests/deep_world_test.cpp
        tests/extension_test.cpp
        tests/falling_cells_test.cpp
        tests/flat_key_map_test.cpp
        tests/frame_pace_test.cpp
        tests/gpu_choice_test.cpp
        tests/latest_only_test.cpp
        tests/loading_watch_test.cpp
        tests/material_textures_test.cpp
        tests/mesh_residency_test.cpp
        tests/minimap_test.cpp
        tests/options_test.cpp
        tests/parameter_file_test.cpp
        tests/planet_seasons_test.cpp
        tests/range_allocator_test.cpp
        tests/cell_tones_test.cpp
        tests/seasons_test.cpp
        tests/shadow_grid_test.cpp
        tests/sound_synth_test.cpp
        tests/soundscape_test.cpp
        tests/theme_test.cpp)
    target_include_directories(sphorex_viewer_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
    target_compile_definitions(sphorex_viewer_tests PRIVATE
        SPHOREX_EXAMPLES="${PROJECT_SOURCE_DIR}/examples" SPHOREX_SHADERS="${CMAKE_CURRENT_SOURCE_DIR}/shaders"
        SPHOREX_STEPS="${CMAKE_CURRENT_SOURCE_DIR}/assets/steps"
        SPHOREX_THEMES="${CMAKE_CURRENT_SOURCE_DIR}/assets/themes")
    target_link_libraries(sphorex_viewer_tests PRIVATE sphorex_viewer_ui sphorex_viewer_scene sphorex_warnings)
    sphorex_discover_tests(sphorex_viewer_tests)
endif()
