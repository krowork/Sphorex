#include "deep_controls.hpp"

#include "calendar.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>

namespace sphorex::viewer {

namespace {

constexpr double kLookPerPixel = 0.0025;  // radians
constexpr double kWheelFactor = 1.25;     // the speed's, a notch
constexpr double kLeastSpeed = 0.5;       // m/s
constexpr double kMostSpeed = 2e5;        // m/s
constexpr double kFastFactor = 8.0;       // with Shift
/// Walking, what is this much over the feet does not stop them: the knees
/// must be clear.
constexpr double kKneeM = 0.3;
/// The body is as wide as twice this (m), looked at in this many points
/// around the eye and the knees: it does not go into nooks narrower.
constexpr double kBodyM = 0.25;
constexpr int kBodyPoints = 8;
/// Walking, a step up to this high (m: a cell and some) is climbed, in
/// lifts of this much.
constexpr double kClimbM = 1.0;
constexpr double kClimbLiftM = 0.25;
/// Against a wall, a move goes along it, less what goes into it. Which way
/// the wall faces is told by which of the points around the eye are solid:
/// in this many directions, this far off (m: within a cell, and a cell off).
constexpr int kWallProbes = 16;
constexpr std::array<double, 2> kWallProbeM{0.5, 1.0};
/// How much a move along a wall keeps off it, for each try, by its length:
/// in a nook of a jagged wall, it backs off it to go on.
constexpr std::array<double, 5> kKeepOff{0.0, 0.5, 1.0, 2.0, 4.0};
/// Walking and falling, moves are made in parts of at most this much of a
/// cell, so that none goes through a wall or a floor; in this many parts at
/// most.
constexpr double kPartOfCell = 0.5;
constexpr int kMostParts = 64;
/// In orbit: the latitude stays within this of the poles (where the north
/// is nowhere), a pixel of the mouse turns the planet by this much (rad)
/// from kStartRadii and less the nearer, as do the keys a second, and the
/// eye eases to where it is asked in about this (s).
constexpr double kOrbitMostLatitude = 89.0 * std::numbers::pi / 180.0;
constexpr double kOrbitPerPixel = 0.003;
constexpr double kOrbitKeysPerSecond = 0.8;
constexpr double kOrbitEaseS = 0.12;

/// Is it clear for the body there: neither the eye nor, walking, the knees,
/// nor what is around them within the body's radius, in something solid?
bool clear_at(const DeepWorld& world, const Vec3& eye, bool walking) {
    const DeepCamera::Frame l = DeepCamera{eye}.local();
    const auto clear_around = [&](const Vec3& centre) {
        if (world.solid(centre)) return false;
        for (int k = 0; k < kBodyPoints; ++k) {
            const double angle = 2.0 * std::numbers::pi * k / kBodyPoints;
            if (world.solid(centre + (l.ahead * std::cos(angle) + l.right * std::sin(angle)) * kBodyM)) return false;
        }
        return true;
    };
    return clear_around(eye) && (!walking || clear_around(eye - l.up * (DeepWalker::kEyeHeight - kKneeM)));
}

/// Moves the eye level by metres ahead and to the right, if it is clear
/// where it goes or, walking, a step over it. Whether it moved.
bool move_level(const DeepWorld& world, DeepCamera& camera, double forward, double right, bool walking) {
    DeepCamera next = camera;
    next.move(forward, right, 0.0);
    if (clear_at(world, next.eye, walking)) {
        camera = next;
        return true;
    }
    if (!walking) return false;
    for (double lift = kClimbLiftM; lift <= kClimbM + 1e-9; lift += kClimbLiftM) {
        DeepCamera raised = camera;
        raised.move(0.0, 0.0, lift);
        if (world.solid(raised.eye)) return false;  // a roof
        DeepCamera onto = raised;
        onto.move(forward, right, 0.0);
        if (clear_at(world, onto.eye, true)) {
            camera = onto;
            return true;
        }
    }
    return false;
}

/// The level direction away from what is solid around the eye (and, walking,
/// around its knees); none if nothing is.
Vec3 away_from_walls(const DeepWorld& world, const DeepCamera& camera, bool walking) {
    const DeepCamera::Frame l = camera.local();
    Vec3 away;
    for (int k = 0; k < kWallProbes; ++k) {
        const double angle = 2.0 * std::numbers::pi * k / kWallProbes;
        const Vec3 dir = l.ahead * std::cos(angle) + l.right * std::sin(angle);
        for (const double r : kWallProbeM) {
            if (world.solid(camera.eye + dir * r)) away -= dir;
            if (walking && world.solid(camera.eye - l.up * (DeepWalker::kEyeHeight - kKneeM) + dir * r)) away -= dir;
        }
    }
    return away.length() > 1e-9 ? away.normalized() : Vec3{};
}

/// Moves the eye level as asked or, if that is blocked, along what blocks
/// it, less what goes into it. Whether it moved.
bool slide(const DeepWorld& world, DeepCamera& camera, double forward, double right, bool walking) {
    if (move_level(world, camera, forward, right, walking)) return true;
    const Vec3 away = away_from_walls(world, camera, walking);
    if (away.length() == 0.0) return false;
    // The move, as a vector: ahead (level) and to the right, as move() does.
    const DeepCamera::Frame l = camera.local();
    const Vec3 level = l.ahead * std::cos(camera.heading) + l.right * std::sin(camera.heading);
    const Vec3 side = cross(level, l.up).normalized();
    const Vec3 move = level * forward + side * right;
    const double into = dot(move, away);
    if (into >= 0.0) return false;  // not against it
    const Vec3 along = move - away * into;
    // A wall of cells is jagged: going along it, the eye may have to keep
    // off it, the more the farther in a nook between its cells.
    const double length = along.length();
    for (const double off : kKeepOff) {
        const Vec3 m = along + away * (off * length);
        if (move_level(world, camera, dot(m, level), dot(m, side), walking)) return true;
    }
    return false;
}

/// In how many parts to make a move of `length` (m).
int parts_of(const DeepWorld& world, double length, bool walking) {
    if (!walking) return 1;
    const double part = kPartOfCell * world.ball().shell_thickness();
    return std::clamp(static_cast<int>(std::ceil(length / part)), 1, kMostParts);
}

}  // namespace

void DeepWalker::step(const DeepWorld& world, DeepCamera& camera, const DeepInput& input, double dt) {
    camera.turn(kLookPerPixel * input.look_x, -kLookPerPixel * input.look_y);
    speed_ = std::clamp(speed_ * std::pow(kWheelFactor, input.wheel), kLeastSpeed, kMostSpeed);
    if (input.switch_walking) {
        walking_ = !walking_;
        fall_ = 0.0;
    }
    const double step = speed_ * dt * (input.fast ? kFastFactor : 1.0);
    const double forward = step * input.forward;
    const double right = step * input.right;
    double up = walking_ ? 0.0 : step * input.up;
    if (walking_) {
        // On the ground, unless going up: the feet stay in the cell they
        // stood in for a while after a jump.
        const Vec3 feet = camera.eye - camera.eye.normalized() * kEyeHeight;
        if (fall_ <= 0.0 && world.solid(feet)) {
            fall_ = input.jump ? kJumpSpeed : 0.0;
        } else {
            fall_ -= kGravity * dt;
        }
        up = fall_ * dt;
    }
    if (forward != 0.0 || right != 0.0) {
        const int parts = parts_of(world, std::hypot(forward, right), walking_);
        for (int i = 0; i < parts; ++i) {
            if (!slide(world, camera, forward / parts, right / parts, walking_)) break;
        }
    }
    if (up != 0.0) {
        const int parts = parts_of(world, std::abs(up), walking_);
        for (int i = 0; i < parts; ++i) {
            DeepCamera next = camera;
            next.move(0.0, 0.0, up / parts);
            if (world.solid(next.eye)) {
                fall_ = 0.0;  // on the ground, or under a roof
                break;
            }
            camera = next;
        }
    }
}

void DeepOrbit::start(const DeepCamera& camera, double sea_radius, double least_m, bool at_once) {
    sea_radius_ = sea_radius;
    least_m_ = least_m;
    const Vec3 dir = camera.eye.normalized();
    lat_ = to_lat_ = std::clamp(std::asin(std::clamp(dir.z, -1.0, 1.0)), -kOrbitMostLatitude, kOrbitMostLatitude);
    lon_ = to_lon_ = std::atan2(dir.y, dir.x);
    height_ = std::clamp(camera.eye.length() - sea_radius_, least_m_, most_m());
    to_height_ = std::clamp(kStartRadii * sea_radius_, least_m_, most_m());
    if (at_once) height_ = to_height_;
}

void DeepOrbit::step(DeepCamera& camera, const DeepInput& input, double dt) {
    // Nearer, the planet turns slower: the ground under the eye goes by
    // about as fast on the screen at any height.
    const double near = std::min(1.0, to_height_ / (kStartRadii * sea_radius_));
    // The mouse drags the planet; the keys move the eye: W to the north
    // (up on the screen), D to the east.
    const double east = kOrbitKeysPerSecond * dt * input.right - kOrbitPerPixel * input.look_x;
    const double north = kOrbitKeysPerSecond * dt * input.forward + kOrbitPerPixel * input.look_y;
    // A turn across the screen is a longer one in longitude nearer a pole.
    to_lon_ = std::remainder(to_lon_ + near * east / std::max(0.2, std::cos(to_lat_)), 2.0 * std::numbers::pi);
    to_lat_ = std::clamp(to_lat_ + near * north, -kOrbitMostLatitude, kOrbitMostLatitude);
    to_height_ = std::clamp(to_height_ * std::pow(kWheelFactor, -input.wheel), least_m_, most_m());

    const double ease = 1.0 - std::exp(-dt / kOrbitEaseS);
    lat_ += (to_lat_ - lat_) * ease;
    lon_ += std::remainder(to_lon_ - lon_, 2.0 * std::numbers::pi) * ease;
    lon_ = std::remainder(lon_, 2.0 * std::numbers::pi);
    height_ = std::exp(std::log(height_) + (std::log(to_height_) - std::log(height_)) * ease);

    const Vec3 dir{std::cos(lat_) * std::cos(lon_), std::cos(lat_) * std::sin(lon_), std::sin(lat_)};
    camera.eye = dir * (sea_radius_ + height_);
    camera.heading = 0.0;
    camera.pitch = -0.5 * std::numbers::pi;
}

double time_at_hour(const star::StarSystem& star, double t_days, const Vec3& place, double hour) {
    const double day_days = star.solar_day_hours() / 24.0;
    if (!std::isfinite(day_days)) return t_days;
    // The days are not all as long (the orbit is not a circle): a step or
    // two more puts it on the hour.
    double t = t_days;
    for (int step = 0; step < 3; ++step) {
        const std::optional<double> now = calendar_date(star, t, place).hour;
        if (!now) return t_days;
        double ahead = std::fmod(hour - *now, 24.0);
        if (step == 0 && ahead < 0.0) ahead += 24.0;
        if (step > 0 && ahead > 12.0) ahead -= 24.0;
        if (step > 0 && ahead < -12.0) ahead += 24.0;
        t += ahead / 24.0 * std::abs(day_days);
    }
    return t;
}

}  // namespace sphorex::viewer
