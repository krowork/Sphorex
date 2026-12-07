// Micro-framework de tests sin dependencias externas.
#pragma once

#include <cmath>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace sphorex_test {

struct TestCase {
    std::string name;
    std::function<void()> fn;
};

std::vector<TestCase>& registry();
int& failure_count();

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) {
        registry().push_back({name, std::move(fn)});
    }
};

inline void report_failure(const char* file, int line, const std::string& what) {
    ++failure_count();
    std::cerr << "    FALLO " << file << ':' << line << ": " << what << '\n';
}

}  // namespace sphorex_test

#define SPHOREX_CONCAT_INNER(a, b) a##b
#define SPHOREX_CONCAT(a, b) SPHOREX_CONCAT_INNER(a, b)

#define TEST_CASE(name)                                                                   \
    static void name();                                                                   \
    static const ::sphorex_test::Registrar SPHOREX_CONCAT(registrar_, name){#name, name}; \
    static void name()

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) ::sphorex_test::report_failure(__FILE__, __LINE__, #cond); \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                                   \
    do {                                                                                        \
        const double sphorex_a_ = static_cast<double>(a);                                       \
        const double sphorex_b_ = static_cast<double>(b);                                       \
        if (!(std::abs(sphorex_a_ - sphorex_b_) <= (tol))) {                                    \
            ::sphorex_test::report_failure(__FILE__, __LINE__,                                  \
                                           std::string(#a " ≈ " #b ": ") +                     \
                                               std::to_string(sphorex_a_) + " vs " +            \
                                               std::to_string(sphorex_b_));                     \
        }                                                                                       \
    } while (0)

#define CHECK_THROWS(expr)                                                              \
    do {                                                                                \
        bool sphorex_threw_ = false;                                                    \
        try {                                                                           \
            (void)(expr);                                                               \
        } catch (...) {                                                                 \
            sphorex_threw_ = true;                                                      \
        }                                                                               \
        if (!sphorex_threw_)                                                            \
            ::sphorex_test::report_failure(__FILE__, __LINE__, "no lanzó: " #expr);     \
    } while (0)
