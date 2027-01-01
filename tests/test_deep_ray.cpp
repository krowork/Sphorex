// Tests of the cells a ray goes through.
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <random>

using namespace sphorex;

namespace {

/// Is a point in a cell, or as near it as `least`? One on a face is of either.
bool near_cell(const DeepBall& ball, const DeepCellId& cell, const Vec3& point, double least) {
    if (ball.locate(point) == cell) return true;
    if (point.length() < least) return cell.shell == 0;  // all of them meet at the centre
    for (int k = 0; k < 27; ++k) {
        const Vec3 off{k % 3 - 1.0, k / 3 % 3 - 1.0, k / 9 - 1.0};
        if (ball.locate(point + off * (0.5 * least)) == cell) return true;
    }
    return false;
}

/// Of a ray followed for a distance: how many cells, and how many of them are
/// not as they should. Each must begin where the last ended, and hold the
/// middle of its stretch of the ray, but for rounding (`least`): so none is
/// missing between them.
struct Followed {
    std::size_t cells = 0;
    std::size_t wrong = 0;
    double to = 0.0;  ///< how far it got
};
Followed follow(const DeepBall& ball, const Vec3& from, const Vec3& direction, double distance, double least) {
    Followed out;
    DeepRay ray(ball, from, direction);
    out.to = ray.enters();
    for (; ray.cell() && ray.enters() <= distance && out.cells < 100'000; ray.next()) {
        ++out.cells;
        const bool on = ray.enters() == out.to && ray.leaves() >= ray.enters();
        const bool holds = near_cell(ball, *ray.cell(), ray.at(0.5 * (ray.enters() + ray.leaves())), least);
        if (!on || !holds || !ball.is_cell(*ray.cell())) ++out.wrong;
        out.to = ray.leaves();
    }
    return out;
}

Vec3 any_direction(std::mt19937_64& random) {
    std::normal_distribution<double> normal;
    return Vec3{normal(random), normal(random), normal(random)}.normalized();
}

}  // namespace

TEST_CASE(deep_ray_passes_over_no_cell) {
    // Cells of a metre, a quarter of it and some centimetres on the Earth.
    std::mt19937_64 random(7);
    for (const int depth : {45, 49, 54}) {
        const DeepBall ball({.radius = 6.391e6, .depth = depth});
        const double cell = ball.shell_thickness();
        for (int i = 0; i < 300; ++i) {
            const Vec3 up = any_direction(random), from = up * 6.371e6, way = any_direction(random);
            const Vec3 level = (way - up * dot(way, up)).normalized();
            for (const Vec3& along : {way, level, up, -up}) {
                const Followed ray = follow(ball, from, along, 40.0 * cell, 1e-6);
                CHECK(ray.wrong == 0);
                CHECK(ray.cells >= 30 && ray.cells < 200);
                CHECK(ray.to >= 40.0 * cell);
            }
        }
    }
}

TEST_CASE(deep_ray_goes_on_from_corners_and_edges) {
    const DeepBall ball({.radius = 6.391e6, .depth = 45});
    std::mt19937_64 random(11);
    for (int i = 0; i < 200; ++i) {
        // One in four at a corner of the cube, where three quads meet.
        const Vec3 near = i % 4 == 0 ? Vec3{1.0, i % 8 == 0 ? 1.0 : -1.0, 1.0}.normalized() : any_direction(random);
        const DeepCellId id = *ball.locate(near * 6.371e6);
        const SphericalQuad quad = ball.quad(id);
        const double radius = ball.boundary(id.shell);
        const Vec3 corner = quad.at[0] * radius, next = quad.at[1] * radius;
        for (const Vec3& along : {next - corner, corner - next, corner, -corner, any_direction(random)}) {
            const Followed ray = follow(ball, corner, along, 20.0, 1e-6);
            CHECK(ray.wrong == 0);
            CHECK(ray.cells >= 10 && ray.cells < 200);
            CHECK(ray.to >= 20.0);
        }
    }
}

TEST_CASE(deep_ray_crosses_the_whole_ball) {
    // Through the shells of all depths, from out of it on one side to the other.
    const DeepBall ball({.radius = 1.0, .depth = 9});
    std::mt19937_64 random(3);
    for (int i = 0; i < 300; ++i) {
        const Vec3 from = any_direction(random) * 3.0;
        const Vec3 through = any_direction(random) * (i % 3 == 0 ? 0.0 : 0.9);
        const Vec3 along = (through - from).normalized();
        const Followed ray = follow(ball, from, along, 10.0, 1e-6);
        const double nearest = -dot(from, along);
        const double half = std::sqrt(1.0 - (from + along * nearest).length_squared());
        CHECK(ray.wrong == 0);
        CHECK(ray.cells > 2);
        CHECK_NEAR(ray.to, nearest + half, 1e-9);
        CHECK_NEAR(DeepRay(ball, from, along).enters(), nearest - half, 1e-9);
        CHECK(!DeepRay(ball, from, from).cell());  // away from it
    }
    DeepRay past(ball, {3.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
    CHECK(!past.cell());
    past.next();
    CHECK(!past.cell());
    const double none = std::numeric_limits<double>::quiet_NaN();
    CHECK(!DeepRay(ball, {none, 0.0, 0.0}, {1.0, 0.0, 0.0}).cell());
}
