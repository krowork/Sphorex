# The examples of docs/extending.md: built and run with the tests, so that they
# stay true.
add_executable(sphorex_example_lava_planet lava_planet.cpp)
target_link_libraries(sphorex_example_lava_planet PRIVATE sphorex::procgen sphorex_warnings)
add_test(NAME sphorex_example.lava_planet COMMAND sphorex_example_lava_planet)
set_tests_properties(sphorex_example.lava_planet PROPERTIES LABELS sphorex_tests)
