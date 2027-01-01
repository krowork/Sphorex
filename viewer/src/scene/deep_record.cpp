// The frames of --record and the moves between them: see deep_record.hpp.
#include "scene/deep_record.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>

namespace sphorex::viewer {

namespace {

/// A frame is saved once all in view is in, but at least kLeastWaitFrames
/// after the last move.
constexpr int kLeastWaitFrames = 3;
/// The tracers of a map drift this long (s) between two frames.
constexpr double kTracerS = 1.0 / 15.0;
/// --record-walk: a walk is made in steps of at most this long (s).
constexpr double kWalkStepS = 0.05;
/// --record-turn in the isometric view: so long a step (s) that nothing is left
/// of its easing.
constexpr double kSettledS = 1000.0;
/// The balls that --record-dig digs (radius, m).
constexpr double kDigRadius = 1.5;
/// How far to the side what it lets loose takes who watches to be (m).
constexpr double kBesideM = 1000.0;
constexpr double kDegree = std::numbers::pi / 180.0;

/// Digs a ball where the centre of the view meets the ground, as far as a blast
/// reaches: from there a tree is seen whole as it falls.
/// True if it did.
bool dig(DeepWorld& world, const DeepCamera& camera) {
    const auto hit = world.cast_to_dig(camera.eye, camera.frame().ahead, kBlastReachM);
    if (!hit) return false;
    world.changes().fill(hit->point, kDigRadius, static_cast<std::uint8_t>(terrain::DeepMaterial::Air));
    return true;
}

}  // namespace

std::optional<std::filesystem::path> DeepRecorder::due(bool all_in) {
    ++waited_;
    if (waited_ < kLeastWaitFrames || !all_in) return std::nullopt;
    return next();
}

std::filesystem::path DeepRecorder::next() const {
    char name[32];
    std::snprintf(name, sizeof name, "frame_%04d.png", saved_);
    return std::filesystem::path(options_.record_dir) / name;
}

bool DeepRecorder::saved() {
    waited_ = 0;
    return ++saved_ >= options_.record_frames;
}

DeepRecorder::Moved DeepRecorder::step(const RecordScene& scene) const {
    scene.t_days += options_.record_hours / 24.0;
    Moved moved;
    if (scene.orbit != nullptr) {
        step_orbit(scene);
        moved.landed = scene.orbit->landed();
    } else if (scene.iso != nullptr) {
        step_iso(scene);
    } else {
        moved = step_ground(scene);
    }
    if (scene.maps != nullptr) scene.maps->advance(kTracerS);
    if (scene.waves_s != nullptr) *scene.waves_s += kTracerS;
    return moved;
}

void DeepRecorder::step_orbit(const RecordScene& scene) const {
    DeepOrbit& orbit = *scene.orbit;
    if (options_.record_land_s <= 0.0) {
        if (options_.record_spin_deg != 0.0) orbit.spin(scene.camera, options_.record_spin_deg * kDegree);
        return;
    }
    // Down to where the eye stood before orbit, looking as it did.
    if (!orbit.flying()) {
        const Vec3 place = scene.left_eye.eye.normalized();
        const double ground = scene.world.terrain().sea_radius() + scene.world.surface_elevation(place);
        orbit.fly_to(place, ground, options_.deep_params.height_m, scene.left_eye.heading, scene.left_eye.pitch);
    }
    orbit.step(scene.camera, DeepInput{}, options_.record_land_s);
}

void DeepRecorder::step_iso(const RecordScene& scene) const {
    DeepInput input;
    input.turn = options_.record_turn_deg * kDegree;
    scene.iso->step(scene.camera, scene.world, input, 1.0, kSettledS);  // no look: any height in pixels
}

DeepRecorder::Moved DeepRecorder::step_ground(const RecordScene& scene) const {
    bool dug = false;
    // To watch what falls, only once.
    const int digs = options_.record_fall_s > 0.0 && saved_ > 1 ? 0 : options_.record_digs;
    for (int i = 0; i < digs; ++i) dug = dig(scene.world, scene.camera) || dug;
    std::optional<Blast> blast;
    if (options_.record_blast_kg > 0.0 && saved_ <= 1) {
        if (const auto hit = scene.world.cast_to_dig(scene.camera.eye, scene.camera.frame().ahead, kBlastReachM)) {
            blast = Blast{hit->before, options_.record_blast_kg};
            dug = scene.world.changes().explode(blast->place, blast->kg) > 0 || dug;
        }
    }
    if (options_.record_fall_s > 0.0) {
        // As if who watches were far to the right: what turns over goes to the
        // left, across the view, not away from the eye, where it would not be seen to.
        const Vec3 beside = scene.camera.eye + scene.camera.frame().right * kBesideM;
        // What takes some frames in the window, in this one.
        const auto finish = [&] {
            while (!scene.world.changes().only_falls()) dug = scene.world.changes().fall(0.0, beside).changed || dug;
        };
        finish();
        (void)scene.world.changes().fall(options_.record_fall_s, beside);
        finish();
    } else {
        scene.world.changes().settle();
    }
    // All the water that runs in, before the frame.
    while (!scene.world.changes().still()) scene.world.changes().flow(1.0);
    if (options_.record_walk_m > 0.0) {
        // On foot, along the heading, as W does, at the walker's speed.
        const double seconds = options_.record_walk_m / scene.walker.speed();
        const int steps = std::max(1, static_cast<int>(std::ceil(seconds / kWalkStepS)));
        DeepInput ahead;
        ahead.forward = 1.0;
        for (int i = 0; i < steps; ++i) scene.walker.step(scene.world, scene.camera, ahead, seconds / steps);
    }
    scene.camera.turn(options_.record_turn_deg * kDegree, 0.0);
    return {.dug = dug, .blast = blast, .seconds = options_.record_fall_s};
}

}  // namespace sphorex::viewer
