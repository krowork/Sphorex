// Tests of the grid of the shadows' texels: still on the ground as the eye
// moves and the sun turns.
#include "scene/shadow_grid.hpp"

#include "test_framework.hpp"

#include <cmath>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr double kTexel = 1.5;
constexpr double kTolerance = 0.002;
const Vec3 kEye = Vec3{0.3, -0.5, 0.8}.normalized() * 6'371'040.0;

Vec3 sun_at(double angle) { return Vec3{std::cos(angle), std::sin(angle), 0.3}.normalized(); }

/// Where in a texel a place is, across the rays, of the map drawn from an eye.
std::pair<double, double> phase(ShadowGrid& grid, const Vec3& eye, const Vec3& place) {
    const Vec3 d = place - grid.centre_near(eye, kTexel);
    const auto within = [](double x) { return x / kTexel - std::floor(x / kTexel); };
    return {within(dot(d, grid.u())), within(dot(d, grid.v()))};
}
/// How far apart two are, in texels.
double apart(const std::pair<double, double>& a, const std::pair<double, double>& b) {
    const auto one = [](double x, double y) {
        const double d = std::abs(x - y);
        return std::min(d, 1.0 - d);
    };
    return std::max(one(a.first, b.first), one(a.second, b.second));
}

}  // namespace

TEST_CASE(shadow_grid_is_still_as_the_eye_moves) {
    ShadowGrid grid;
    const Vec3 tree = kEye + Vec3{20.0, 10.0, -5.0};
    grid.turn_to(sun_at(1.0), kEye, kTolerance);
    const auto first = phase(grid, kEye, tree);
    // Drawn again four times a second on the way, the sun turning as it does.
    for (int i = 1; i <= 60; ++i) {
        const Vec3 eye = kEye + Vec3{1.7, -0.9, 0.4} * i;
        grid.turn_to(sun_at(1.0 + 1.8e-5 * i), eye, kTolerance);
        CHECK(apart(phase(grid, eye, tree), first) < 1e-3);
        const Vec3 off = grid.centre_near(eye, kTexel) - eye;
        CHECK(std::abs(dot(off, grid.u())) <= kTexel && std::abs(dot(off, grid.v())) <= kTexel);
    }
}

TEST_CASE(shadow_grid_turns_with_the_sun_about_the_eye) {
    // Once the sun has turned enough the grid does, but near the eye its
    // texels stay all but where they were.
    ShadowGrid grid;
    const Vec3 tree = kEye + Vec3{20.0, 10.0, -5.0};
    grid.turn_to(sun_at(1.0), kEye, kTolerance);
    auto last = phase(grid, kEye, tree);
    const Vec3 sun = grid.sun();
    for (int i = 1; i <= 20; ++i) {
        grid.turn_to(sun_at(1.0 + 0.0025 * i), kEye, kTolerance);
        const auto now = phase(grid, kEye, tree);
        CHECK(apart(now, last) < 0.1);
        last = now;
    }
    CHECK(grid.angle_to(sun) > 0.04);
}
