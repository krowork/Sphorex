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

// Uso: sphorex_tests [filtro]  — ejecuta los tests cuyo nombre contiene `filtro`.
int main(int argc, char** argv) {
    using namespace sphorex_test;
    const std::string_view filter = argc > 1 ? argv[1] : "";
    int run = 0;
    int failed_tests = 0;
    for (const TestCase& test : registry()) {
        if (!filter.empty() && test.name.find(filter) == std::string::npos) {
            continue;
        }
        const int before = failure_count();
        std::cout << "[ RUN  ] " << test.name << '\n';
        try {
            test.fn();
        } catch (const std::exception& e) {
            report_failure(__FILE__, __LINE__, std::string("excepción: ") + e.what());
        }
        ++run;
        if (failure_count() != before) {
            ++failed_tests;
            std::cout << "[ FAIL ] " << test.name << '\n';
        } else {
            std::cout << "[  OK  ] " << test.name << '\n';
        }
    }
    std::cout << '\n' << run - failed_tests << '/' << run << " tests correctos\n";
    return failed_tests == 0 && run > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
