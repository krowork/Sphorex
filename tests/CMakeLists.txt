add_executable(sphorex_tests test_main.cpp test_sphorex.cpp test_procgen.cpp)
target_link_libraries(sphorex_tests PRIVATE sphorex::sphorex sphorex::procgen sphorex_warnings)
add_test(NAME sphorex_tests COMMAND sphorex_tests)
