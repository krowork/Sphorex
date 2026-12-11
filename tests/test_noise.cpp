// Tests of the gradient noise.
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>

using namespace sphorex;
using namespace sphorex::terrain;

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

TEST_CASE(noise_of_three_seeds_at_once) {
    const GradientNoise x(1), y(2), z(3);
    for (int i = 0; i < 200; ++i) {
        const Vec3 p{0.37 * i - 30.0, 11.0 - 0.21 * i, 0.05 * i};
        const Vec3 all = fbm3(x, y, z, p, 4);
        CHECK(all.x == x.fbm(p, 4) && all.y == y.fbm(p, 4) && all.z == z.fbm(p, 4));
    }
    CHECK(fbm3(x, y, z, {0.3, 0.2, 0.1}, 0).length() == 0.0);
}
