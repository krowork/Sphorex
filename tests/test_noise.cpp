// Tests of the gradient noise.
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <span>
#include <vector>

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

TEST_CASE(noise_with_its_cell_is_the_same_to_the_bit) {
    const GradientNoise noise(7);
    NoiseCell cell;
    std::mt19937_64 rng(3);
    std::uniform_real_distribution<double> step(-0.3, 0.3);
    Vec3 p{1234.5, -77.25, 9.75};
    for (int i = 0; i < 20000; ++i) {
        p += Vec3{step(rng), step(rng), step(rng)};  // often in the same cell
        CHECK(noise(p, cell) == noise(p));
    }
}

TEST_CASE(noise_at_many_points_is_the_same_to_the_bit) {
    const GradientNoise noise(11);
    std::mt19937_64 rng(5);
    std::uniform_real_distribution<double> step(-0.4, 0.4);
    // Points far from the origin, as the finest octaves of a planet's detail
    // are, and more of them than a batch, with and without their cells.
    std::vector<Vec3> points(150);
    std::vector<double> out(points.size());
    NoiseCells cells;
    Vec3 origin{4.1e6, -2.7e6, 3.3e6};
    for (int round = 0; round < 200; ++round) {
        origin += Vec3{step(rng), step(rng), step(rng)};  // often in the same cells as before
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto at = static_cast<double>(i);
            points[i] = origin * std::ldexp(1.0, -static_cast<int>(i % 23)) + Vec3{0.37 * at, -0.11 * at, 0.5 * at};
        }
        noise(points, out);
        for (std::size_t i = 0; i < points.size(); ++i) CHECK(out[i] == noise(points[i]));
        const std::size_t lanes = std::min(points.size(), NoiseCells::kLanes);
        noise(std::span<const Vec3>(points.data(), lanes), cells, std::span<double>(out.data(), lanes));
        for (std::size_t i = 0; i < lanes; ++i) CHECK(out[i] == noise(points[i]));
    }
    noise(std::span<const Vec3>{}, std::span<double>{});  // none: nothing to do
}
