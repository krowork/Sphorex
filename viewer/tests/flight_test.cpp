// Tests of the camera's flight between the orbit and the surface (no window or GPU required).
#include "flight.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <cmath>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr double kTop = 1.0, kGround = 0.93, kEyeHeight = 0.01;

/// Looks at the planet's centre with the north up, as the orbit camera.
CameraPose orbit(const Vec3& towards, double distance) {
    const Vec3 zenith = towards.normalized();
    return {zenith * distance, zenith * -1.0, tangent_frame(zenith).north, 45.0};
}

CameraPose surface_pose(const Vec3& towards, double heading, double pitch) {
    const Vec3 zenith = towards.normalized();
    const TangentFrame frame = tangent_frame(zenith);
    const Vec3 level = frame.north * std::cos(heading) + frame.east * std::sin(heading);
    return {zenith * (kGround + kEyeHeight), level * std::cos(pitch) + zenith * std::sin(pitch),
            zenith * std::cos(pitch) - level * std::sin(pitch), 60.0};
}

double apart(const CameraPose& a, const CameraPose& b) {
    return std::max({(a.eye - b.eye).length(), (a.ahead - b.ahead).length(), (a.up - b.up).length(),
                     std::abs(a.fovy - b.fovy) / 60.0});
}

/// Calls f(path, orbit, surface) for near and far places, the same one and the opposite one.
template <class F>
void for_each_flight(F&& f) {
    const Vec3 place{0.4, -0.7, 0.3};
    for (const double distance : {1.05, 3.4, 40.0}) {
        for (const Vec3& from : {place, place * -1.0, Vec3{0.5, -0.6, 0.35}, Vec3{-0.3, 0.2, -0.9}, Vec3{0.02, 0.01, 1.0}}) {
            for (const double heading : {0.0, 2.0, -3.0}) {
                const CameraPose a = orbit(from, distance), b = surface_pose(place, heading, 0.2);
                f(FlightPath(a, b, kEyeHeight, kTop), a, b);
            }
        }
    }
}

}  // namespace

TEST_CASE(a_flight_joins_both_cameras) {
    for_each_flight([](const FlightPath& path, const CameraPose& a, const CameraPose& b) {
        CHECK(path.fits());
        CHECK(apart(path.at(0.0).pose, a) < 1e-5);
        CHECK(apart(path.at(1.0).pose, b) < 1e-5);
        CHECK_NEAR(path.at(1.0).height, kEyeHeight, 1e-9);
    });
}

TEST_CASE(a_flight_is_smooth) {
    for_each_flight([](const FlightPath& path, const CameraPose&, const CameraPose&) {
        constexpr int kSteps = 1000;
        double turn = 0.0, move = 0.0, skew = 0.0;
        CameraPose last = path.at(0.0).pose;
        for (int i = 1; i <= kSteps; ++i) {
            const CameraPose pose = path.at(static_cast<double>(i) / kSteps).pose;
            turn = std::max({turn, (pose.ahead - last.ahead).length(), (pose.up - last.up).length()});
            move = std::max(move, (pose.eye - last.eye).length() / last.eye.length());
            skew = std::max({skew, std::abs(dot(pose.ahead, pose.up)), std::abs(pose.ahead.length() - 1.0)});
            last = pose;
        }
        CHECK(turn < 0.025);
        CHECK(move < 0.025);
        CHECK(skew < 1e-9);
    });
}

TEST_CASE(a_flight_never_enters_the_ground) {
    for_each_flight([](const FlightPath& path, const CameraPose&, const CameraPose& b) {
        bool over = true;
        for (int i = 0; i <= 1000; ++i) {
            const Vec3 eye = path.at(i / 1000.0).pose.eye;
            const bool arrived = (eye.normalized() - b.eye.normalized()).length() < 1e-5;
            over = over && eye.length() > (arrived ? kGround + 0.99 * kEyeHeight : kTop);
        }
        CHECK(over);
    });
    // From within the ground there is no way over it.
    CHECK(!FlightPath(orbit({1.0, 0.0, 0.0}, 0.6), surface_pose({0.0, 1.0, 0.0}, 0.0, 0.0), kEyeHeight, kTop).fits());
}

TEST_CASE(a_flight_can_turn_back) {
    Flight flight{FlightPath(orbit({1.0, 0.0, 0.0}, 3.4), surface_pose({0.0, 1.0, 0.0}, 0.0, 0.0), kEyeHeight, kTop)};
    CHECK(!flight.advance(100.0));  // a long frame
    const double before = flight.share;
    CHECK(before > 0.0);
    flight.advance(0.02);
    flight.landing = false;
    flight.advance(0.02);
    CHECK_NEAR(flight.share, before, 1e-12);
    int frames = 0;
    while (!flight.advance(0.02) && frames < 1000) ++frames;
    CHECK(flight.share == 0.0);
    flight.landing = true;
    frames = 0;
    while (!flight.advance(0.02) && frames < 1000) ++frames;
    CHECK_NEAR(frames * 0.02, Flight::kSeconds, 0.05);
}
