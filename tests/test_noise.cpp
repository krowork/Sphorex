// Tests of the gradient noise.
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>

using namespace sphorex;
using namespace sphorex::procgen;

TEST_CASE(noise_is_deterministic_and_bounded) {
    const GradientNoise a(42), b(42), c(43);
    double max_abs = 0.0;
    bool differs = false;
    for (int i = 0; i < 2000; ++i) {
        const Vec3 p{0.37 * i - 100.0, 0.11 * i, -0.53 * i + 7.0};
        CHECK(a(p) == b(p));
        if (a(p) != c(p)) differs = true;
        max_abs = std::max(max_abs, std::abs(a(p)));
        CHECK(std::abs(a.fbm(p, 5)) <= 1.5);
    }
    CHECK(differs);
    CHECK(max_abs > 0.2 && max_abs <= 1.5);
    CHECK_NEAR(a(Vec3{3, -2, 5}), 0.0, 1e-15);  // zero at lattice points
}
