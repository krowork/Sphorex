add_executable(sphorex_tests
    test_main.cpp
    test_sphorex.cpp
    test_biomes.cpp
    test_climate.cpp
    test_climate_map.cpp
    test_clouds.cpp
    test_glaciation.cpp
    test_moon.cpp
    test_noise.cpp
    test_parameters.cpp
    test_planet_cells.cpp
    test_planet_models.cpp
    test_precipitation.cpp
    test_rivers.cpp
    test_star_system.cpp
    test_tectonics.cpp
    test_voxel_planet.cpp)
target_link_libraries(sphorex_tests PRIVATE sphorex::sphorex sphorex::procgen sphorex_warnings)
add_test(NAME sphorex_tests COMMAND sphorex_tests)
