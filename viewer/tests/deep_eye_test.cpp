// Tests of the cameras of a deep planet and how the eye goes from one to
// another (no window or GPU required).
#include "scene/deep_eye.hpp"
#include "test_framework.hpp"

#include <cmath>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr double kFrame = 1.0 / 60.0;
constexpr double kLeastOrbit = 40'000.0;
constexpr double kEyeHeight = 1.7;

const DeepWorld& world() {
    static const DeepWorld made(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    return made;
}

/// On the surface, looking somewhere through the binoculars.
DeepEye standing() {
    DeepCamera camera = world().stand(20.0, 10.0, kEyeHeight);
    camera.heading = 0.5;
    camera.set_zoom(4.0);
    return DeepEye(camera, kLeastOrbit);
}

bool same(const DeepCamera& a, const DeepCamera& b) {
    return a.eye == b.eye && a.heading == b.heading && a.pitch == b.pitch && a.fovy == b.fovy && a.focus_m == b.focus_m;
}

/// Steps with nothing asked until it lands, or some seconds pass.
bool step(DeepEye& eye, double seconds) {
    for (double t = 0.0; t < seconds; t += kFrame) {
        if (eye.step(world(), DeepInput{}, 860.0, kFrame)) return true;
    }
    return false;
}

}  // namespace

TEST_CASE(deep_eye_goes_back_to_where_it_was) {
    using enum DeepCameraMode;
    for (const DeepCameraMode above : {Orbit, Isometric}) {
        DeepEye eye = standing();
        const DeepCamera start = eye.camera;
        CHECK(eye.mode() == Surface && !eye.from_above() && eye.near_surface());
        CHECK(eye.orbit() == nullptr && eye.iso() == nullptr);
        CHECK(!step(eye, 0.1) && same(eye.camera, start));

        eye.go_to(above, world());
        CHECK(eye.mode() == above && eye.from_above());
        CHECK((eye.orbit() != nullptr) == (above == Orbit) && (eye.iso() != nullptr) == (above == Isometric));
        CHECK(eye.near_surface() == (above == Orbit));  // flying up to orbit, still
        CHECK(!step(eye, DeepOrbit::kRiseS + 0.5));
        CHECK(!eye.near_surface() && !same(eye.camera, start));
        // By way of the other too.
        eye.go_to(above == Orbit ? Isometric : Orbit, world());
        CHECK(!step(eye, 1.0));
        CHECK(same(eye.left(), start));
        eye.go_to(Surface, world());
        CHECK(eye.mode() == Surface && same(eye.camera, start));
    }
}

TEST_CASE(deep_eye_stays_in_the_camera_it_is_in) {
    DeepEye eye = standing();
    eye.go_to(DeepCameraMode::Surface, world());
    CHECK(eye.mode() == DeepCameraMode::Surface);
    eye.go_to(DeepCameraMode::Isometric, world());
    (void)step(eye, DeepIso::kFlyS + 0.1);
    eye.iso()->set_distance(5'000.0);
    eye.go_to(DeepCameraMode::Isometric, world());
    CHECK(eye.iso()->distance_asked() == 5'000.0);
}

TEST_CASE(deep_eye_changes_its_window_between_cameras) {
    DeepEye eye = standing();
    // The binoculars are left on the surface.
    eye.go_to(DeepCameraMode::Orbit, world());
    CHECK(eye.camera.fovy == DeepCamera::kWideFovy);
    (void)step(eye, DeepOrbit::kRiseS + 0.1);
    // From orbit, the isometric view is from as far as it goes.
    eye.go_to(DeepCameraMode::Isometric, world());
    CHECK(eye.iso()->distance_asked() == DeepIso::kMostM);
    (void)step(eye, DeepIso::kFlyS + 0.1);
    CHECK(eye.camera.fovy == DeepIso::kFovy && eye.camera.focus_m > 0.0);
    // Back to orbit its window widens little by little.
    eye.go_to(DeepCameraMode::Orbit, world());
    CHECK(eye.camera.fovy == DeepIso::kFovy && eye.camera.focus_m == 0.0);
    (void)step(eye, 0.2);
    CHECK(eye.camera.fovy > DeepIso::kFovy && eye.camera.fovy < DeepCamera::kWideFovy);
    (void)step(eye, 5.0);
    CHECK(eye.camera.fovy == DeepCamera::kWideFovy);
    // From the surface, the isometric view starts near.
    DeepEye other = standing();
    other.go_to(DeepCameraMode::Isometric, world());
    CHECK(other.iso()->distance_asked() == DeepIso::kStartM);
}

TEST_CASE(deep_eye_lands_where_it_is_clicked) {
    for (const bool orbit : {true, false}) {
        DeepEye eye = standing();
        if (orbit) {
            eye.start_in_orbit(world());
            CHECK(eye.mode() == DeepCameraMode::Orbit && !eye.orbit()->flying());
        } else {
            eye.start_isometric(world(), 2'000.0, 860.0);
            CHECK(eye.mode() == DeepCameraMode::Isometric && !eye.iso()->flying());
        }
        CHECK(!step(eye, 0.5));
        // Off the planet, a click does nothing.
        if (orbit) {
            eye.click(world(), 1.0, 1.0, 1.5, kEyeHeight);
            CHECK(!eye.orbit()->flying());
        }
        eye.click(world(), 0.1, 0.1, 1.5, kEyeHeight);
        CHECK(orbit ? eye.orbit()->flying() : eye.iso()->flying());
        CHECK(step(eye, DeepOrbit::kFlyMostS + 1.0));
        CHECK(eye.from_above());  // until it is told to
        eye.land();
        CHECK(eye.mode() == DeepCameraMode::Surface);
        CHECK(eye.camera.fovy == DeepCamera::kWideFovy && eye.camera.focus_m == 0.0);
        const Vec3 dir = eye.camera.eye.normalized();
        CHECK_NEAR(eye.camera.eye.length() - world().terrain().sea_radius() - world().surface_elevation(dir), kEyeHeight,
                   1e-3);
    }
}

TEST_CASE(deep_eye_keeps_its_height_over_ground_made_again) {
    terrain::DeepTerrainParams params;
    params.detail_amplitude_m *= 0.5;
    const DeepWorld again(params, DeepWorldOptions{});
    DeepEye eye = standing();
    const DeepEye::Heights before = eye.heights_over(world());
    CHECK(std::abs(again.height_over_ground(eye.camera.eye) - before.camera) > 1.0);  // other ground
    eye.keep_heights(again, before);
    CHECK_NEAR(again.height_over_ground(eye.camera.eye), before.camera, 1e-3);
    CHECK_NEAR(again.height_over_ground(eye.left().eye), before.left, 1e-3);

    // From above only the eye left on the surface moves.
    DeepEye above = standing();
    above.go_to(DeepCameraMode::Orbit, world());
    (void)step(above, DeepOrbit::kRiseS + 0.1);
    const DeepCamera high = above.camera;
    above.keep_heights(again, above.heights_over(world()));
    CHECK(same(above.camera, high));
    CHECK_NEAR(again.height_over_ground(above.left().eye), before.left, 1e-3);
}
