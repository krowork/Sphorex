#include "lighting.hpp"

#include <cmath>
#include <memory>

namespace sphorex::viewer {

namespace {

/// How bright the far stars (assets/starmap.jpg) are drawn, with the planet.
constexpr double kStarBrightness = 1.0;

}  // namespace

bool starlit(const Scene& scene, const DisplayOptions& display) {
    return display.star_light && scene.models.star_system != nullptr;
}

double scene_per_km(const Scene& scene) {
    const terrain::VoxelPlanet& planet = *scene.models.planet;
    return planet.sea_radius() / planet.planet_radius_km();
}

Lighting frame_lighting(const Scene& scene, const DisplayOptions& display, double t_days, const LightingView& view) {
    Lighting lighting;
    const bool lit = starlit(scene, display);
    if (lit) {
        const star::StarSystem& star = *scene.models.star_system;
        lighting.mode = display.daily_mean ? Lighting::Mode::DailyMean : Lighting::Mode::Star;
        lighting.star_direction = star.star_direction(t_days);
        const double a_over_r = star.params().semi_major_axis_au / star.star_distance_au(t_days);
        lighting.flux_scale = a_over_r * a_over_r;
        // With the daily mean the hour is not shown: the stars stay as at the
        // start of the sidereal day.
        const double day = star.sidereal_day_hours() / 24.0;
        const star::StarSystem::BodyAxes axes = star.body_axes(display.daily_mean ? day * std::floor(t_days / day) : t_days);
        lighting.axes_among_stars = {axes.x, axes.y, axes.z};
        lighting.star_angle = star.star_angular_radius(t_days);
        if (const std::shared_ptr<const star::Moon>& moon = scene.models.moon; moon && !display.daily_mean) {
            const double km = scene_per_km(scene);
            const star::StarSystem::BodyAxes own = moon->axes(t_days);
            lighting.moon = {moon->position_km(t_days) * km, moon->params().radius_km * km, {own.x, own.y, own.z},
                             moon->params().albedo, scene.models.planet->sea_radius()};
            lighting.starlight = moon->starlight_at(t_days, view.eye / km);
        }
    }
    if (scene.settings.planet) lighting.stars = kStarBrightness;
    if (view.on_surface && display.faces && lit) {
        lighting.air = view.arrival;
        lighting.air_look = display.air;
        if (lighting.mode == Lighting::Mode::Star) lighting.shadows = lighting.air;
    }
    // Under the water what is far fades into it, within some eye heights.
    if (view.on_surface && view.under_water_eye_height) lighting.underwater = 1.0 / (10.0 * *view.under_water_eye_height);
    return lighting;
}

}  // namespace sphorex::viewer
