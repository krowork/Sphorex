// Sphorex Viewer — how a frame is lit: by the star, its daily mean or a
// headlight, through how much air, with the moon and the stars. Free of any
// windowing dependency, like scene.hpp, so that it can be tested alone; the
// renderer draws with it.
#pragma once

#include "atmosphere.hpp"
#include "display_options.hpp"
#include "scene.hpp"

#include <sphorex/types.hpp>

#include <array>
#include <optional>

namespace sphorex::viewer {

/// How the faces are lit.
struct Lighting {
    enum class Mode { Headlight = 0, Star = 1, DailyMean = 2 };
    Mode mode = Mode::Headlight;
    /// Unit direction to the star, scene frame (Star; DailyMean uses only its
    /// z, the sine of the star's declination).
    Vec3 star_direction{0.0, 0.0, 1.0};
    /// DailyMean: flux now / flux at the mean distance (semi-major axis).
    double flux_scale = 1.0;
    /// Star: how dark the shadows of the last cast_shadows() are on the faces,
    /// from 0 = none to 1.
    double shadows = 0.0;
    /// Star and DailyMean: how much the air around a camera on the surface is
    /// seen, from 0 = none to 1: its sky, the light of it and how it dims what is far.
    double air = 0.0;
    AirLook air_look;
    /// Brightness of the far stars behind all (0 = none), and the frame of
    /// the scene's axes among them (StarSystem::body_axes()).
    double stars = 0.0;
    std::array<Vec3, 3> axes_among_stars{Vec3{1.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0}, Vec3{0.0, 0.0, 1.0}};
    /// Star: angular radius (radians) of the star's disc, for the eclipses.
    double star_angle = 0.0;
    /// Star: share of the star's disc seen from the camera, past the moon (it
    /// darkens the sky in an eclipse).
    double starlight = 1.0;
    /// Star: the moon, in the scene's frame and units (radius 0 = none).
    struct MoonLook {
        Vec3 centre;
        double radius = 0.0;
        /// Its own axes (star::Moon::axes()), which its markings turn with.
        std::array<Vec3, 3> axes{Vec3{1.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0}, Vec3{0.0, 0.0, 1.0}};
        double albedo = 0.12;
        double planet_radius = 1.0;  ///< of the planet, whose shadow falls on it
    } moon;
    /// How thick the water around the eye is, when it is under water (0 =
    /// not): the share of the light lost per unit of the scene.
    double underwater = 0.0;
};

/// Where a frame is seen from.
struct LightingView {
    Vec3 eye;                 ///< the camera, in the scene's frame and units
    bool on_surface = false;  ///< the surface camera, or a flight to or from it
    /// How much of the air is seen around it: 0 in orbit, 1 on the surface.
    double arrival = 0.0;
    /// The eye's height over the ground, when it is under water (not in flight).
    std::optional<double> under_water_eye_height = std::nullopt;
};

/// The star's light is shown: the planet is, and the star light is switched on.
[[nodiscard]] bool starlit(const Scene& scene, const DisplayOptions& display);

/// Scene units to the kilometre (the sea is at the planet's radius).
[[nodiscard]] double scene_per_km(const Scene& scene);

/// How a frame of the scene is lit at time t: by the star, its daily mean or
/// the camera's headlight (without the star light), with the moon and its
/// eclipses, the far stars, and from the surface the air around and the
/// water over the eye.
[[nodiscard]] Lighting frame_lighting(const Scene& scene, const DisplayOptions& display, double t_days,
                                      const LightingView& view);

}  // namespace sphorex::viewer
