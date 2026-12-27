# The examples of docs/extending.md: built and run with the tests, so that they
# stay true.
foreach(example IN ITEMS lava_planet mushroom_wood)
    add_executable(sphorex_example_${example} ${example}.cpp)
    target_link_libraries(sphorex_example_${example} PRIVATE sphorex::procgen sphorex_warnings)
    add_test(NAME sphorex_example.${example} COMMAND sphorex_example_${example})
    set_tests_properties(sphorex_example.${example} PROPERTIES LABELS sphorex_tests)
endforeach()
