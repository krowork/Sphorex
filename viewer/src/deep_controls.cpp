#include "deep_controls.hpp"

#include <algorithm>
#include <cmath>

namespace sphorex::viewer {

namespace {

constexpr double kLookPerPixel = 0.0025;  // radians
constexpr double kWheelFactor = 1.25;     // the speed's, a notch
constexpr double kLeastSpeed = 0.5;       // m/s
constexpr double kMostSpeed = 2e5;        // m/s
constexpr double kFastFactor = 8.0;       // with Shift
/// Walking, what is this much over the feet does not stop them (a step).
constexpr double kStep = 0.3;  // m

/// Moves the eye, unless where it would go (or, walking, under it to its
/// knees) is in something solid.
void move_clear(const DeepWorld& world, DeepCamera& camera, double forward, double right, double up, bool walking) {
    DeepCamera next = camera;
    next.move(forward, right, up);
    const Vec3 down = -next.eye.normalized();
    const bool blocked = world.solid(next.eye) ||
                         (walking && world.solid(next.eye + down * (DeepWalker::kEyeHeight - kStep)));
    if (!blocked) camera = next;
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
    if (forward != 0.0 || right != 0.0) move_clear(world, camera, forward, right, 0.0, walking_);
    if (up != 0.0) {
        const Vec3 before = camera.eye;
        move_clear(world, camera, 0.0, 0.0, up, false);
        if (camera.eye == before) fall_ = 0.0;  // on the ground, or under a roof
    }
}

double hour_after(double hour, double hours) {
    const double h = std::fmod(hour + hours, 24.0);
    const double wrapped = h < 0.0 ? h + 24.0 : h;
    return wrapped < 24.0 ? wrapped : 0.0;  // -1e-17 + 24 rounds to 24
}

}  // namespace sphorex::viewer
