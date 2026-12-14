// Tests of the deterministic random numbers.
#include "test_framework.hpp"

#include <sphorex/random.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <span>

using namespace sphorex;

TEST_CASE(random_is_splitmix64) {
    // The same numbers on every platform: those of SplitMix64 from the seed.
    Random random(42);
    CHECK(random.bits() == 0xBDD732262FEB6E95ull);
    CHECK(random.bits() == 0x28EFE333B266F103ull);
    CHECK(random.bits() == 0x47526757130F9F52ull);
    Random again(42);
    CHECK(again.unit() == static_cast<double>(0xBDD732262FEB6E95ull >> 11) * 0x1.0p-53);
    CHECK(Random(1).bits() != Random(2).bits());
}

TEST_CASE(random_draws_stay_in_their_range) {
    Random random(7);
    double low = 1.0, high = 0.0, sum = 0.0;
    constexpr int kDraws = 100000;
    for (int i = 0; i < kDraws; ++i) {
        const double u = random.unit();
        low = std::min(low, u);
        high = std::max(high, u);
        sum += u;
    }
    CHECK(low >= 0.0 && high < 1.0 && low < 0.001 && high > 0.999);
    CHECK_NEAR(sum / kDraws, 0.5, 0.01);
    for (int i = 0; i < 1000; ++i) {
        const double x = random.uniform(-2.0, 3.0);
        CHECK(x >= -2.0 && x < 3.0);
    }
    // Every value below n, each about as often.
    std::array<int, 6> count{};
    for (int i = 0; i < 60000; ++i) ++count[static_cast<std::size_t>(random.below(6))];
    for (const int n : count) CHECK(n > 9500 && n < 10500);
    CHECK(random.below(1) == 0);
}

TEST_CASE(random_shuffles_into_a_permutation) {
    std::array<int, 50> items{};
    std::iota(items.begin(), items.end(), 0);
    Random random(3);
    random.shuffle(std::span(items));
    std::array<int, 50> sorted = items;
    std::sort(sorted.begin(), sorted.end());
    bool same = true;
    for (std::size_t i = 0; i < sorted.size(); ++i) same = same && sorted[i] == static_cast<int>(i);
    CHECK(same);
    CHECK(!std::is_sorted(items.begin(), items.end()));
    // The same seed, the same order.
    std::array<int, 50> again{};
    std::iota(again.begin(), again.end(), 0);
    Random(3).shuffle(std::span(again));
    CHECK(again == items);
}
