#include "scene/deep_controls.hpp"

#include "scene/calendar.hpp"
#include "scene/easing.hpp"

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
/// As high, following the ground's top up or down a slope: the slopes of
/// the cells are up to some 50°, as steep as a cell is high over its
/// triangle, and their joins are jagged.
constexpr double kSlopeKneeM = 0.7;
/// The body is as wide as twice this (m), looked at in this many points
/// around the eye and the knees: it does not go into nooks narrower.
constexpr double kBodyM = 0.25;
constexpr int kBodyPoints = 8;
/// Walking, a step up to this high (m: a cell and some) is climbed, in
/// lifts of this much where the ground is not followed.
constexpr double kClimbM = 1.0;
constexpr double kClimbLiftM = 0.25;
/// Walking on the ground, the feet follow it: up to kClimbM, and down to
/// this much (m: less than a cell, so that a step down is a fall). The
/// ground's top is looked for in strides of this much, then to within
/// kGroundPrecisionM, and the feet stand kGroundSinkM under it, so that they
/// stay on the ground. Were it less precise, the eye would rise and sink by
/// it from frame to frame, and the ground at its feet tremble.
constexpr double kStepDownM = 0.6;
constexpr double kGroundStrideM = 0.05;
constexpr double kGroundPrecisionM = 2e-5;
constexpr double kGroundSinkM = 0.004;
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
/// Flying down, the way across takes this share of the time, the more the
/// farther (up to the far side of the planet); the way down starts at this
/// share of it; and under this height (m) the eye turns from straight down
/// to the horizon.
constexpr double kFlyCrossLeast = 0.25;
constexpr double kFlyCrossMost = 0.6;
constexpr double kFlyDownFrom = 0.4;
constexpr double kFlyLevelM = 2000.0;
/// Flying up, from at least this high over the ground (m).
constexpr double kFlyLeastOverM = 0.5;
/// Isometric: the keys move by this many heights of the window a second (and
/// with Shift, as many times more), the eye eases to where it is asked in
/// about this (s), and to the height of the ground in this; it keeps this much
/// of its distance over the ground, but no more than so much (m), and on its
/// flights at least so much.
constexpr double kIsoKeysPerSecond = 0.7;
constexpr double kIsoFastFactor = 3.0;
constexpr double kIsoEaseS = 0.12;
constexpr double kIsoGroundEaseS = 0.25;
constexpr double kIsoClearOfDistance = 0.1;
constexpr double kIsoClearMostM = 20.0;
constexpr double kIsoFlyClearM = 1.0;
/// The ground clicked on is looked for in this many strides.
constexpr int kIsoPickStrides = 1024;

/// The surface (the ground's, or the water's) towards `dir`, from the centre.
double surface_radius(const DeepWorld& world, const Vec3& dir) {
    return world.terrain().sea_radius() + world.surface_elevation(dir);
}

/// The level direction of a heading at a place.
Vec3 level_at(const Vec3& place, double heading) {
    const DeepCamera::Frame l = DeepCamera{place}.local();
    return l.ahead * std::cos(heading) + l.right * std::sin(heading);
}

/// Turns the camera to look along `ahead` (unit).
void look_along(DeepCamera& camera, const Vec3& ahead) {
    const DeepCamera::Frame l = camera.local();
    camera.heading = std::atan2(dot(ahead, l.right), dot(ahead, l.ahead));
    camera.pitch = std::asin(std::clamp(dot(ahead, l.up), -1.0, 1.0));
}

/// Is it clear for the body there: neither the eye nor, walking, the knees
/// (`knee` m over the feet), nor what is around them within the body's
/// radius, in something solid?
bool clear_at(const DeepWorld& world, const Vec3& eye, bool walking, double knee = kKneeM) {
    const DeepCamera::Frame l = DeepCamera{eye}.local();
    const auto clear_around = [&](const Vec3& centre) {
        if (world.solid(centre)) return false;
        for (int k = 0; k < kBodyPoints; ++k) {
            const double angle = 2.0 * std::numbers::pi * k / kBodyPoints;
            if (world.solid(centre + (l.ahead * std::cos(angle) + l.right * std::sin(angle)) * kBodyM)) return false;
        }
        return true;
    };
    return clear_around(eye) && (!walking || clear_around(eye - l.up * (DeepWalker::kEyeHeight - knee)));
}

/// How far to move the feet, at `feet`, up (+) or down (−) along `up` to
/// stand on the top of the ground there: up out of what is solid within
/// `most_up`, or down through air to it within `most_down`; nullopt if
/// neither (in a wall, or over a drop).
std::optional<double> to_ground(const DeepWorld& world, const Vec3& feet, const Vec3& up, double most_up,
                                double most_down) {
    const auto solid = [&](double h) { return world.solid(feet + up * h); };
    // Between a height in the ground and one over it: the top, a little
    // under it.
    const auto top = [&](double in, double over) {
        while (std::abs(over - in) > kGroundPrecisionM) {
            const double mid = 0.5 * (in + over);
            (solid(mid) ? in : over) = mid;
        }
        return std::min(in, over) - kGroundSinkM;
    };
    if (solid(0.0)) {
        for (double h = kGroundStrideM; h <= most_up + 1e-9; h += kGroundStrideM) {
            if (!solid(h)) return top(h - kGroundStrideM, h);
        }
        return std::nullopt;
    }
    for (double h = -kGroundStrideM; h >= -most_down - 1e-9; h -= kGroundStrideM) {
        if (solid(h)) return top(h, h + kGroundStrideM);
    }
    return std::nullopt;
}

/// Moves the eye level by metres ahead and to the right, if it is clear
/// where it goes or, walking, a step over it; on the ground (`grounded`),
/// the feet follow its top, up a slope or down it. Whether it moved.
bool move_level(const DeepWorld& world, DeepCamera& camera, double forward, double right, bool walking,
                bool grounded) {
    DeepCamera next = camera;
    next.move(forward, right, 0.0);
    if (walking) {
        // Where the feet go, onto the top of the ground: up out of it, or
        // down to it if they stood on it. Rising needs room over the eye.
        const Vec3 up = next.eye.normalized();
        const Vec3 feet = next.eye - up * DeepWalker::kEyeHeight;
        const bool in_ground = world.solid(feet);
        if (in_ground || grounded) {
            const std::optional<double> lift = to_ground(world, feet, up, kClimbM, grounded ? kStepDownM : 0.0);
            if (lift) {
                DeepCamera onto = next;
                onto.move(0.0, 0.0, *lift);
                DeepCamera raised = camera;
                raised.move(0.0, 0.0, std::max(0.0, *lift));
                if (!world.solid(raised.eye) && clear_at(world, onto.eye, true, kSlopeKneeM)) {
                    camera = onto;
                    return true;
                }
            }
        }
    }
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
bool slide(const DeepWorld& world, DeepCamera& camera, double forward, double right, bool walking, bool grounded) {
    if (move_level(world, camera, forward, right, walking, grounded)) return true;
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
        if (move_level(world, camera, dot(m, level), dot(m, side), walking, grounded)) return true;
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

bool DeepWalker::occupies(const DeepWorld& world, const DeepCamera& camera, const DeepCellId& cell) const {
    constexpr double kStrideM = 0.4;  // under half a cell
    const DeepCamera::Frame l = camera.local();
    for (double down = 0.0; down < (walking_ ? kEyeHeight : kStrideM); down += kStrideM) {
        const Vec3 centre = camera.eye - l.up * down;
        if (world.ball().locate(centre) == cell) return true;
        for (int k = 0; k < kBodyPoints; ++k) {
            const double angle = 2.0 * std::numbers::pi * k / kBodyPoints;
            const Vec3 side = (l.ahead * std::cos(angle) + l.right * std::sin(angle)) * kBodyM;
            if (world.ball().locate(centre + side) == cell) return true;
        }
    }
    return false;
}

void DeepWalker::rise_out(const DeepWorld& world, DeepCamera& camera) const {
    DeepCamera risen = camera;
    for (double up = 0.0; up <= kMostRiseM; up += kClimbLiftM) {
        if (clear_at(world, risen.eye, walking_)) {
            camera = risen;
            return;
        }
        risen.move(0.0, 0.0, kClimbLiftM);
    }
}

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
    bool grounded = false;  // standing on the ground, not jumping
    if (walking_) {
        // On the ground, unless going up: the feet stay in the cell they
        // stood in for a while after a jump.
        const Vec3 feet = camera.eye - camera.eye.normalized() * kEyeHeight;
        if (fall_ <= 0.0 && world.solid(feet)) {
            fall_ = input.jump ? kJumpSpeed : 0.0;
            grounded = !input.jump;
        } else {
            fall_ -= kGravity * dt;
        }
        up = fall_ * dt;
    }
    grounded_ = grounded;
    if (forward != 0.0 || right != 0.0) {
        const int parts = parts_of(world, std::hypot(forward, right), walking_);
        for (int i = 0; i < parts; ++i) {
            if (!slide(world, camera, forward / parts, right / parts, walking_, grounded)) break;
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

void DeepOrbit::start(const DeepCamera& camera, double sea_radius, double least_m, bool at_once,
                      double ground_radius) {
    sea_radius_ = sea_radius;
    least_m_ = least_m;
    flight_.reset();
    landed_ = false;
    const Vec3 dir = camera.eye.normalized();
    lat_ = to_lat_ = std::clamp(std::asin(std::clamp(dir.z, -1.0, 1.0)), -kOrbitMostLatitude, kOrbitMostLatitude);
    lon_ = to_lon_ = std::atan2(dir.y, dir.x);
    to_height_ = std::clamp(kStartRadii * sea_radius_, least_m_, most_m());
    if (at_once) {
        height_ = to_height_;
        return;
    }
    const double ground = ground_radius > 0.0 ? ground_radius : sea_radius_;
    const double over = std::max(kFlyLeastOverM, camera.eye.length() - ground);
    height_ = ground + over - sea_radius_;
    const Vec3 under{std::cos(lat_) * std::cos(lon_), std::cos(lat_) * std::sin(lon_), std::sin(lat_)};
    flight_ = Flight{.from = under,
                     .to = under,
                     .ground_radius = ground,
                     .from_over = over,
                     .to_over = std::max(over, sea_radius_ + to_height_ - ground),
                     .far = 0.0,
                     .down_from = 0.0,
                     .seconds = kRiseS,
                     .lands = false,
                     .low_heading = std::remainder(camera.heading, 2.0 * std::numbers::pi),
                     .low_pitch = camera.pitch,
                     .low_over = over};
}

void DeepOrbit::fly_to(const Vec3& place, double ground_radius, double eye_height, double heading, double pitch) {
    const Vec3 from{std::cos(lat_) * std::cos(lon_), std::cos(lat_) * std::sin(lon_), std::sin(lat_)};
    const Vec3 to = place.normalized();
    // Far across the planet, it rises half way across (up to twice as high)
    // to see where it goes; and it takes the longer.
    const double far = std::acos(std::clamp(dot(from, to), -1.0, 1.0)) / std::numbers::pi;
    const double cross_part = kFlyCrossLeast + (kFlyCrossMost - kFlyCrossLeast) * far;
    landed_ = false;
    flight_ = Flight{.from = from,
                     .to = to,
                     .ground_radius = ground_radius,
                     .from_over = std::max(eye_height, sea_radius_ + height_ - ground_radius),
                     .to_over = eye_height,
                     .far = far,
                     .down_from = kFlyDownFrom * cross_part,
                     .seconds = kFlyLeastS + (kFlyMostS - kFlyLeastS) * std::sqrt(far),
                     .lands = true,
                     .low_heading = heading,
                     .low_pitch = pitch,
                     .low_over = eye_height};
}

void DeepOrbit::stop_flight() noexcept {
    if (!flight_) return;
    flight_.reset();
    // Back up to the orbit, if it was under it.
    to_lat_ = lat_;
    to_lon_ = lon_;
    height_ = std::max(height_, 1.0);
    to_height_ = std::clamp(height_, least_m_, most_m());
}

void DeepOrbit::spin(DeepCamera& camera, double east) {
    stop_flight();
    lon_ = to_lon_ = std::remainder(lon_ + east, 2.0 * std::numbers::pi);
    step(camera, DeepInput{}, 0.0);
}

std::optional<Vec3> DeepOrbit::pick(const DeepCamera& camera, double x, double y, double aspect) const {
    const DeepCamera::Frame f = camera.frame();
    const double half = std::tan(0.5 * camera.fovy);
    const Vec3 ray = (f.ahead + f.right * (x * half * aspect) + f.up * (y * half)).normalized();
    // Where the ray first meets the sphere: |eye + s·ray| = sea radius.
    const double b = dot(camera.eye, ray);
    const double c = dot(camera.eye, camera.eye) - sea_radius_ * sea_radius_;
    const double disc = b * b - c;
    if (disc < 0.0) return std::nullopt;
    const double s = -b - std::sqrt(disc);
    if (s < 0.0) return std::nullopt;
    return camera.eye + ray * s;
}

void DeepOrbit::fly(DeepCamera& camera, double dt) {
    Flight& fl = *flight_;
    fl.t = std::min(1.0, fl.t + dt / fl.seconds);
    // Across the planet first, in the first `cross_part` of the time, rising
    // half way the farther it goes; up or down from `down_from` on, from
    // height to height over the ground as their logarithms. Low, the way
    // across is done: the end of a landing is straight down.
    const double cross_part = kFlyCrossLeast + (kFlyCrossMost - kFlyCrossLeast) * fl.far;
    const double u = std::clamp(fl.t / cross_part, 0.0, 1.0);
    const double down = smoothstep(fl.down_from, 1.0, fl.t);
    const double log_from = std::log(fl.from_over), log_to = std::log(fl.to_over);
    const double over =
        std::exp(log_from + (log_to - log_from) * down + std::log(1.0 + fl.far) * 4.0 * u * (1.0 - u));
    const double angle = std::acos(std::clamp(dot(fl.from, fl.to), -1.0, 1.0)) * smoothstep(0.0, 1.0, u);
    // Round the axis across both; to the far side of the planet, any.
    Vec3 axis = cross(fl.from, fl.to);
    if (axis.length() < 1e-9) axis = cross(fl.from, std::abs(fl.from.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0});
    axis = axis.normalized();
    const Vec3 dir = u >= 1.0 ? fl.to : (fl.from * std::cos(angle) + cross(axis, fl.from) * std::sin(angle)).normalized();
    lat_ = to_lat_ = std::asin(std::clamp(dir.z, -1.0, 1.0));
    lon_ = to_lon_ = std::atan2(dir.y, dir.x);
    height_ = to_height_ = fl.ground_radius + over - sea_radius_;
    camera.eye = dir * (fl.ground_radius + over);
    // Straight down with the north up from high; near the ground, as it
    // looks there.
    const double log_low = std::log(fl.low_over);
    const double level = 1.0 - smoothstep(log_low, std::max(log_low + 1.0, std::log(kFlyLevelM)), std::log(over));
    camera.heading = fl.low_heading * level;
    camera.pitch = -0.5 * std::numbers::pi + (fl.low_pitch + 0.5 * std::numbers::pi) * level;
    if (fl.t >= 1.0) {
        landed_ = fl.lands;
        flight_.reset();
    }
}

void DeepOrbit::step(DeepCamera& camera, const DeepInput& input, double dt) {
    if (input.look_x != 0.0 || input.look_y != 0.0 || input.forward != 0.0 || input.right != 0.0 ||
        input.wheel != 0.0) {
        stop_flight();
    }
    if (flight_) {
        fly(camera, dt);
        return;
    }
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

void DeepIso::start(const DeepCamera& camera, const DeepWorld& world, double distance_m, bool at_once) {
    landed_ = false;
    flight_.reset();
    focus_ = to_focus_ = camera.eye.normalized();
    ground_ = surface_radius(world, focus_);
    heading_ = to_heading_ = camera.heading;
    set_distance(distance_m);
    distance_ = to_distance_;
    if (!at_once) flight_ = Flight{.from = camera, .to = std::nullopt};
}

void DeepIso::ask(const DeepInput& input, double pixels_high, double dt) {
    set_distance(to_distance_ * std::pow(kWheelFactor, -input.wheel));
    to_heading_ += input.turn;
    // The mouse drags the ground, which stays under it; the keys move the eye.
    // Up the window the ground is seen aslant, and goes by the faster.
    const double high = 2.0 * distance_ * std::tan(0.5 * kFovy);
    const double keys = kIsoKeysPerSecond * dt * high * (input.fast ? kIsoFastFactor : 1.0);
    const double per_pixel = high / std::max(1.0, pixels_high);
    const double right = keys * input.right - per_pixel * input.look_x;
    const double forward = (keys * input.forward + per_pixel * input.look_y) / -std::sin(kPitch);
    if (right == 0.0 && forward == 0.0) return;
    // Ahead as it is seen now: by the north at the place asked for, near a pole
    // it would be another way.
    const Vec3 seen = level_at(focus_, heading_);
    const Vec3 level = (seen - to_focus_ * dot(seen, to_focus_)).normalized();
    to_focus_ = (to_focus_ + (level * forward + cross(level, to_focus_) * right) / ground_).normalized();
}

void DeepIso::ease(const DeepWorld& world, double dt) {
    const double part = 1.0 - std::exp(-dt / kIsoEaseS);
    distance_ = std::exp(std::log(distance_) + (std::log(to_distance_) - std::log(distance_)) * part);
    heading_ += (to_heading_ - heading_) * part;
    // The same way ahead at the next place, where the north may be another:
    // near a pole the view does not spin.
    const Vec3 level = level_at(focus_, heading_);
    focus_ = (focus_ + (to_focus_ - focus_) * part).normalized();
    const DeepCamera::Frame l = DeepCamera{focus_}.local();
    const double turned =
        std::remainder(std::atan2(dot(level, l.right), dot(level, l.ahead)) - heading_, 2.0 * std::numbers::pi);
    heading_ += turned;
    to_heading_ += turned;
    ground_ += (surface_radius(world, focus_) - ground_) * (1.0 - std::exp(-dt / kIsoGroundEaseS));
}

DeepCamera DeepIso::view(const DeepWorld& world) const {
    const Vec3 place = focus_ * ground_;
    const Vec3 ahead = level_at(focus_, heading_) * std::cos(kPitch) + focus_ * std::sin(kPitch);
    DeepCamera camera;
    camera.fovy = kFovy;
    camera.eye = place - ahead * distance_;
    // Over the hill it would be in, looking at the same place.
    const Vec3 up = camera.eye.normalized();
    const double clear = std::min(kIsoClearMostM, kIsoClearOfDistance * distance_);
    camera.eye += up * std::max(0.0, surface_radius(world, up) + clear - camera.eye.length());
    const Vec3 to = place - camera.eye;
    camera.focus_m = to.length();
    look_along(camera, to / camera.focus_m);
    return camera;
}

void DeepIso::fly(DeepCamera& camera, const DeepCamera& view, const DeepWorld& world, double dt) {
    Flight& fl = *flight_;
    fl.t = std::min(1.0, fl.t + dt / kFlyS);
    const DeepCamera& to = fl.to ? *fl.to : view;
    const double s = smoothstep(0.0, 1.0, fl.t);
    const auto between = [s](double a, double b) { return a + (b - a) * s; };
    // From height to height over the lower place's ground about as their
    // logarithms (asinh: also under it).
    const double ground = fl.to ? surface_radius(world, fl.to->eye.normalized()) : ground_;
    const double over = std::sinh(between(std::asinh(fl.from.eye.length() - ground), std::asinh(to.eye.length() - ground)));
    const Vec3 from_dir = fl.from.eye.normalized();
    const Vec3 dir = (from_dir + (to.eye.normalized() - from_dir) * s).normalized();
    camera.eye = dir * (ground + over);
    // Over the hills on the way; gently at first, out of a cave.
    const double lack = surface_radius(world, dir) + kIsoFlyClearM - camera.eye.length();
    camera.eye += dir * (std::max(0.0, lack) * smoothstep(0.0, 0.5, s));
    camera.heading = fl.from.heading + std::remainder(to.heading - fl.from.heading, 2.0 * std::numbers::pi) * s;
    camera.pitch = between(fl.from.pitch, to.pitch);
    camera.fovy = between(fl.from.fovy, to.fovy);
    camera.focus_m = (s < 0.5 ? fl.from : to).focus_m;
    if (fl.t < 1.0) return;
    camera = to;
    landed_ = fl.to.has_value();
    flight_.reset();
}

void DeepIso::step(DeepCamera& camera, const DeepWorld& world, const DeepInput& input, double pixels_high,
                   double dt) {
    if (landed_) return;
    if (!flight_ || !flight_->to) ask(input, pixels_high, dt);
    ease(world, dt);
    const DeepCamera now = view(world);
    if (flight_) {
        fly(camera, now, world, dt);
    } else {
        camera = now;
    }
}

void DeepIso::land_at(const DeepCamera& camera, const DeepWorld& world, const Vec3& place, double eye_height) {
    const Vec3 dir = place.normalized();
    DeepCamera to;
    to.eye = dir * (surface_radius(world, dir) + eye_height);
    to.heading = camera.heading;
    to.pitch = DeepOrbit::kLandPitch;
    landed_ = false;
    flight_ = Flight{.from = camera, .to = to};
}

std::optional<Vec3> DeepIso::pick(const DeepCamera& camera, const DeepWorld& world, double x, double y,
                                  double aspect) {
    const DeepCamera::Frame f = camera.frame();
    const double half = std::tan(0.5 * camera.fovy);
    const Vec3 ray = (f.ahead + f.right * (x * half * aspect) + f.up * (y * half)).normalized();
    const auto over = [&](double s) {
        const Vec3 p = camera.eye + ray * s;
        return p.length() - surface_radius(world, p.normalized());
    };
    // What is seen at the window's top is at most some twice as far as the
    // place looked at.
    const double reach = 4.0 * std::max(camera.focus_m, 1.0);
    double clear = 0.0;
    for (int i = 1; i <= kIsoPickStrides; ++i) {
        double in = reach * i / kIsoPickStrides;
        if (over(in) > 0.0) {
            clear = in;
            continue;
        }
        for (int k = 0; k < 30; ++k) {
            const double mid = 0.5 * (clear + in);
            (over(mid) > 0.0 ? clear : in) = mid;
        }
        return (camera.eye + ray * in).normalized();
    }
    return std::nullopt;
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
