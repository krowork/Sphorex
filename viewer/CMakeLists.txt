# Sphorex Viewer — optional interactive raylib tool. The core library never
# depends on it: only this directory links against raylib.

# Scene model: pure C++ (Sphorex + standard library), testable without a window.
# It works out the clouds on another thread.
find_package(Threads REQUIRED)
add_library(sphorex_viewer_scene STATIC src/atmosphere.cpp src/calendar.cpp src/culling.cpp src/flight.cpp src/gpu_choice.cpp src/lighting.cpp src/parameter_file.cpp src/restart_state.cpp src/scene.cpp src/scene_colors.cpp src/scene_layers.cpp
            src/scene_pick.cpp src/scene_updater.cpp src/settings_changes.cpp src/shadows.cpp
            src/surface.cpp src/view_settings.cpp src/deep_camera.cpp src/deep_world.cpp src/deep_controls.cpp src/deep_weather.cpp
    src/deep_heaps.cpp src/deep_clouds.cpp
            src/mesh_residency.cpp)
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

# The status panels (the planet's and the deep planet's), the cameras, the
# picking of cells, the command line and the scene as the renderer prepares it
# for the GPU: they need raylib but no window, so they can be tested too.
add_library(sphorex_viewer_ui STATIC src/camera_rig.cpp src/cell_picker.cpp src/deep_panel.cpp src/options.cpp src/panel.cpp src/panel_rows.cpp src/panel_rows_climate.cpp
            src/panel_rows_planet.cpp src/renderer_prepare.cpp)
target_link_libraries(sphorex_viewer_ui PUBLIC sphorex_viewer_scene raylib PRIVATE sphorex_warnings)

# The GLSL of the renderer, embedded in it as strings by a generated header.
set(viewer_shaders
    shaders/clouds.frag shaders/clouds.vert shaders/deep.frag shaders/deep.vert shaders/deep_sky.vert shaders/deep_air.glsl shaders/deep_background.frag shaders/deep_cloud_shadow.frag shaders/deep_depth.frag shaders/deep_rays.frag shaders/deep_shadows.glsl shaders/edges.frag shaders/edges.vert
    shaders/faces.frag shaders/faces.vert shaders/light.glsl shaders/moon.frag
    shaders/shadow.frag shaders/sky.frag shaders/sky.vert)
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

add_executable(sphorex_viewer
    ${viewer_shaders_header}
    src/gl_calls.cpp
    src/main.cpp
    src/music.cpp
    src/overlay.cpp
    src/constellations.cpp
    src/deep_app.cpp
    src/deep_renderer.cpp
    src/renderer.cpp
    src/renderer_clouds.cpp
    src/renderer_faces.cpp
    src/screenshot.cpp
    src/renderer_shadows.cpp
    src/shader_program.cpp
    src/renderer_sky.cpp
    src/smooth_target.cpp
    src/viewer_app.cpp
    src/viewer_app_draw.cpp
    src/viewer_app_input.cpp)
# Its files: the map of the stars. Found next to the program (installed), else here.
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
        tests/atmosphere_test.cpp
        tests/calendar_test.cpp
        tests/camera_rig_test.cpp
        tests/cell_picker_test.cpp
        tests/clock_test.cpp
        tests/culling_test.cpp
        tests/deep_controls_test.cpp
        tests/deep_panel_test.cpp
        tests/deep_weather_test.cpp
        tests/deep_world_test.cpp
        tests/latest_only_test.cpp
        tests/mesh_residency_test.cpp
        tests/flight_test.cpp
        tests/gpu_choice_test.cpp
        tests/lighting_test.cpp
        tests/options_test.cpp
        tests/panel_test.cpp
        tests/parameter_file_test.cpp
        tests/restart_state_test.cpp
        tests/planet_clouds_test.cpp
        tests/planet_colors_test.cpp
        tests/planet_scene_test.cpp
        tests/planet_water_test.cpp
        tests/renderer_prepare_test.cpp
        tests/scene_test.cpp
        tests/scene_updater_test.cpp
        tests/settings_changes_test.cpp
        tests/shadows_test.cpp
        tests/surface_test.cpp)
    target_include_directories(sphorex_viewer_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
    target_compile_definitions(sphorex_viewer_tests PRIVATE SPHOREX_EXAMPLES="${PROJECT_SOURCE_DIR}/examples")
    target_link_libraries(sphorex_viewer_tests PRIVATE sphorex_viewer_ui sphorex_viewer_scene sphorex_warnings)
    sphorex_discover_tests(sphorex_viewer_tests)
endif()
