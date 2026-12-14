#include "test_framework.hpp"

#include <cstdlib>
#include <string_view>

namespace sphorex_test {

std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

int& failure_count() {
    static int failures = 0;
    return failures;
}

}  // namespace sphorex_test

// Usage:
//   <tests> [filter]     runs the tests whose name contains `filter` (all without one)
//   <tests> --list       prints the name of every test, one per line
//   <tests> --only name  runs the test of exactly that name (as ctest does)
int main(int argc, char** argv) {
    using namespace sphorex_test;
    const std::string_view first = argc > 1 ? argv[1] : "";
    if (first == "--list") {
        for (const TestCase& test : registry()) std::cout << test.name << '\n';
        return EXIT_SUCCESS;
    }
    const bool exact = first == "--only";
    if (exact && argc != 3) {
        std::cerr << "--only takes the name of one test\n";
        return EXIT_FAILURE;
    }
    const std::string_view filter = exact ? argv[2] : first;
    int run = 0;
    int failed_tests = 0;
    for (const TestCase& test : registry()) {
        if (exact ? test.name != filter : !filter.empty() && test.name.find(filter) == std::string::npos) {
            continue;
        }
        const int before = failure_count();
        std::cout << "[ RUN  ] " << test.name << '\n';
        try {
            test.fn();
        } catch (const std::exception& e) {
            report_failure(__FILE__, __LINE__, std::string("exception: ") + e.what());
        }
        ++run;
        if (failure_count() != before) {
            ++failed_tests;
            std::cout << "[ FAIL ] " << test.name << '\n';
        } else {
            std::cout << "[  OK  ] " << test.name << '\n';
        }
    }
    std::cout << '\n' << run - failed_tests << '/' << run << " tests passed\n";
    return failed_tests == 0 && run > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
