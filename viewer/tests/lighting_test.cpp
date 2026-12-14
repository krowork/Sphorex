// Tests of how a frame is lit (no window or GPU required).
#include "lighting.hpp"
#include "planet_scene_fixtures.hpp"
#include "test_framework.hpp"

#include <cmath>

using namespace sphorex;
using namespace sphorex::viewer;
using namespace sphorex::viewer::test;

namespace {

/// The sky from orbit, far over the planet.
LightingView orbit() { return {.eye = {0.0, 0.0, 10.0}}; }

}  // namespace

TEST_CASE(lighting_follows_the_star) {
    const Scene& scene = base_scene();
    const DisplayOptions display;
    const double t = 40.0;
    CHECK(starlit(scene, display));
    const Lighting lit = frame_lighting(scene, display, t, orbit());
    const star::StarSystem& star = *scene.models.star_system;
    CHECK(lit.mode == Lighting::Mode::Star);
    CHECK(lit.star_direction == star.star_direction(t));
    CHECK_NEAR(lit.star_direction.length(), 1.0, 1e-12);
    CHECK(lit.flux_scale > 0.9 && lit.flux_scale < 1.1);
    CHECK(lit.star_angle == star.star_angular_radius(t));
    CHECK(lit.stars > 0.0);
    // The moon, where it is, at the scene's scale.
    CHECK(scene.models.moon != nullptr);
    CHECK(lit.moon.centre == scene.models.moon->position_km(t) * scene_per_km(scene));
    CHECK_NEAR(lit.moon.radius, scene.models.moon->params().radius_km * scene_per_km(scene), 1e-12);
    // From orbit no air is seen and nothing casts shadows.
    CHECK(lit.air == 0.0 && lit.shadows == 0.0 && lit.underwater == 0.0);
}

TEST_CASE(lighting_shows_the_scale_of_the_scene) {
    const Scene& scene = base_scene();
    const terrain::VoxelPlanet& planet = *scene.models.planet;
    CHECK_NEAR(planet.planet_radius_km() * scene_per_km(scene), planet.sea_radius(), 1e-12);
}

TEST_CASE(lighting_by_the_daily_mean_has_no_hour) {
    const Scene& scene = base_scene();
    DisplayOptions display;
    display.daily_mean = true;
    const double day = scene.models.star_system->sidereal_day_hours() / 24.0;
    const Lighting a = frame_lighting(scene, display, 10.0 * day + 0.1 * day, orbit());
    const Lighting b = frame_lighting(scene, display, 10.0 * day + 0.7 * day, orbit());
    CHECK(a.mode == Lighting::Mode::DailyMean);
    // The stars stay as at the start of the day, and the moon is not shown.
    CHECK(a.axes_among_stars == b.axes_among_stars);
    CHECK(a.moon.radius == 0.0);
}

TEST_CASE(lighting_without_the_star_is_a_headlight) {
    const Scene& scene = base_scene();
    DisplayOptions display;
    display.star_light = false;
    CHECK(!starlit(scene, display));
    const Lighting lit = frame_lighting(scene, display, 40.0, {.eye = {0.0, 0.0, 1.01}, .on_surface = true, .arrival = 1.0});
    CHECK(lit.mode == Lighting::Mode::Headlight);
    CHECK(lit.moon.radius == 0.0 && lit.air == 0.0);  // no air without the star's light
    CHECK(lit.stars > 0.0);                            // the far stars still show around the planet
    // A grid without a planet has none.
    CHECK(frame_lighting(Scene{}, DisplayOptions{}, 40.0, orbit()).stars == 0.0);
}

TEST_CASE(lighting_on_the_surface_goes_through_the_air) {
    const Scene& scene = base_scene();
    DisplayOptions display;
    const LightingView landing{.eye = {0.0, 0.0, 1.01}, .on_surface = true, .arrival = 0.6};
    const Lighting lit = frame_lighting(scene, display, 40.0, landing);
    CHECK(lit.air == 0.6 && lit.shadows == 0.6);
    CHECK(lit.air_look.haze == display.air.haze);
    // By the daily mean nothing casts a shadow.
    display.daily_mean = true;
    CHECK(frame_lighting(scene, display, 40.0, landing).shadows == 0.0);
    // Without its faces the air is not drawn.
    display = {};
    display.faces = false;
    CHECK(frame_lighting(scene, display, 40.0, landing).air == 0.0);
}

TEST_CASE(lighting_under_water_fades_within_eye_heights) {
    const Scene& scene = base_scene();
    LightingView diving{.eye = {0.0, 0.0, 0.99}, .on_surface = true, .arrival = 1.0};
    diving.under_water_eye_height = 0.002;
    CHECK_NEAR(frame_lighting(scene, DisplayOptions{}, 40.0, diving).underwater, 1.0 / 0.02, 1e-9);
    CHECK(frame_lighting(scene, DisplayOptions{}, 40.0, {.eye = {0.0, 0.0, 0.99}, .on_surface = true}).underwater == 0.0);
}
