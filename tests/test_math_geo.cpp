// Tests of the vectors and the great-circle interpolation.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <cmath>

using namespace sphorex;
using namespace sphorex_test;

namespace {

constexpr double kEps = 1e-12;

}  // namespace

TEST_CASE(vec3_basic_operations) {
    const Vec3 a{1, 2, 3};
    const Vec3 b{-2, 0.5, 4};
    CHECK_NEAR(dot(a, b), -2 + 1 + 12, kEps);
    const Vec3 c = cross(a, b);
    CHECK_NEAR(dot(c, a), 0.0, kEps);
    CHECK_NEAR(dot(c, b), 0.0, kEps);
    CHECK_NEAR(Vec3(3, 4, 0).length(), 5.0, kEps);
    CHECK_NEAR(a.normalized().length(), 1.0, kEps);
    CHECK(Vec3{}.normalized() == Vec3{});
    CHECK_NEAR(triple(Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}), 1.0, kEps);
}

TEST_CASE(latitude_and_tangent_frame) {
    CHECK_NEAR(latitude({1.0, 0.0, 0.0}), 0.0, kEps);
    CHECK_NEAR(latitude({0.0, 0.0, 2.0}), kPi / 2.0, kEps);
    CHECK_NEAR(latitude({0.0, 0.0, -1.0}), -kPi / 2.0, kEps);
    CHECK_NEAR(latitude({1.0, 1.0, std::sqrt(2.0)}), kPi / 4.0, kEps);
    CHECK(latitude(Vec3{}) == 0.0);
    // Near the pole the latitude keeps its precision: 1e-9 rad from it.
    CHECK_NEAR(latitude({1e-9, 0.0, 1.0}), kPi / 2.0 - 1e-9, 1e-15);  // asin(z) is off by 1e-9

    const TangentFrame eq = tangent_frame({2.0, 0.0, 0.0});
    CHECK((eq.up - Vec3{1.0, 0.0, 0.0}).length() < kEps);
    CHECK((eq.east - Vec3{0.0, 1.0, 0.0}).length() < kEps);
    CHECK((eq.north - Vec3{0.0, 0.0, 1.0}).length() < kEps);
    const TangentFrame pole = tangent_frame({0.0, 0.0, 1.0});
    CHECK((pole.east - Vec3{1.0, 0.0, 0.0}).length() < kEps);
    CHECK((pole.north - Vec3{0.0, 1.0, 0.0}).length() < kEps);
    for (const Vec3& d : random_directions(200, 7)) {
        const TangentFrame f = tangent_frame(d * 3.0);
        CHECK_NEAR(f.east.length(), 1.0, kEps);
        CHECK_NEAR(f.north.length(), 1.0, kEps);
        CHECK(std::abs(dot(f.east, f.up)) < kEps && std::abs(dot(f.north, f.up)) < kEps);
        CHECK(triple(f.east, f.north, f.up) > 0.0);  // right-handed
        CHECK(f.east.z == 0.0 && f.north.z >= 0.0);  // east is level, north climbs
        // A small step north raises the latitude by its length.
        CHECK_NEAR(latitude(f.up + f.north * 1e-6) - latitude(f.up), 1e-6, 1e-11);
    }
}

TEST_CASE(slerp_constant_speed_and_midpoint) {
    const Vec3 a = Vec3{1, 0.2, -0.3}.normalized();
    const Vec3 b = Vec3{-0.1, 1, 0.5}.normalized();
    const double theta = angle_between(a, b);
    CHECK_NEAR((slerp(a, b, 0.0) - a).length(), 0.0, 1e-14);
    CHECK_NEAR((slerp(a, b, 1.0) - b).length(), 0.0, 1e-14);
    for (double t = 0.0; t <= 1.0; t += 0.125) {
        const Vec3 p = slerp(a, b, t);
        CHECK_NEAR(p.length(), 1.0, 1e-14);
        CHECK_NEAR(angle_between(a, p), t * theta, 1e-12);
        CHECK_NEAR(triple(a, b, p), 0.0, 1e-14);  // on the great circle
    }
    const Vec3 m = geodesic_midpoint(a, b);
    CHECK_NEAR((m - (a + b).normalized()).length(), 0.0, 1e-15);
    // Nearly parallel: no NaN.
    const Vec3 near = Vec3{1, 1e-12, 0}.normalized();
    CHECK_NEAR(slerp(Vec3{1, 0, 0}, near, 0.5).length(), 1.0, 1e-15);
}
