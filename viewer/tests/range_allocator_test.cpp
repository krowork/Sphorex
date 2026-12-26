// Tests of the ranges handed out of a buffer and taken back.
#include "scene/range_allocator.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <random>
#include <vector>

using namespace sphorex::viewer;

TEST_CASE(range_allocator_takes_the_best_fit_and_joins_what_comes_back) {
    RangeAllocator a(100);
    const auto x = a.allocate(10), y = a.allocate(20), z = a.allocate(30);
    CHECK(x == 0u && y == 10u && z == 30u);
    CHECK(a.free_units() == 40 && a.largest_free() == 40);
    a.free(10, 20);
    // 15 fits better in the hole of 20 than at the end.
    CHECK(a.allocate(15) == 10u);
    CHECK(!a.allocate(41));
    a.free(10, 15);
    a.free(0, 10);
    a.free(30, 30);
    // All joined again.
    CHECK(a.free_units() == 100 && a.largest_free() == 100);
    CHECK(a.allocate(100) == 0u);
    CHECK_THROWS(a.free(50, 60));
    a.grow(150);
    CHECK(a.allocate(50) == 100u && a.free_units() == 0);
}

TEST_CASE(range_allocator_never_hands_out_a_unit_twice) {
    RangeAllocator a(10'000);
    std::vector<std::pair<std::size_t, std::size_t>> taken;
    std::vector<int> owner(10'000, 0);
    std::mt19937_64 rng(3);
    for (int step = 0; step < 20'000; ++step) {
        if (taken.empty() || rng() % 3 != 0) {
            const std::size_t size = 1 + rng() % 200;
            const auto first = a.allocate(size);
            if (!first) continue;
            for (std::size_t i = *first; i < *first + size; ++i) CHECK(owner[i]++ == 0);
            taken.emplace_back(*first, size);
        } else {
            const std::size_t k = rng() % taken.size();
            const auto [first, size] = taken[k];
            for (std::size_t i = first; i < first + size; ++i) --owner[i];
            a.free(first, size);
            taken[k] = taken.back();
            taken.pop_back();
        }
        std::size_t used = 0;
        for (const auto& [first, size] : taken) used += size;
        CHECK(a.free_units() == a.capacity() - used);
    }
    for (const auto& [first, size] : taken) a.free(first, size);
    CHECK(a.largest_free() == 10'000);
}
