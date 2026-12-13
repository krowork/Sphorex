// Sphorex Viewer — what changes in a scene with the time: the climate colours,
// the clouds and their rain, and the ice on the water. See SceneUpdater for
// when to call them.
#pragma once

#include "scene.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace sphorex::viewer {

/// Sets the moment the climate colours and describe_cell() show: the season
/// of time t, with the storms of `weather_days` if given.
void set_moment(Scene& scene, double t_days, std::optional<double> weather_days = std::nullopt);
/// Recolours the cells (Scene::colors) for time t when the colour mode follows
/// the climate. Returns false (and changes no colour) otherwise. Sets the
/// moment (set_moment()) either way.
bool recolor_climate(Scene& scene, double t_days, std::optional<double> weather_days = std::nullopt);
/// Sets the sea ice of time t and recolours the top sea cells and the river
/// and lake cells (they freeze and thaw). Returns false (and changes
/// nothing) when there are none.
bool update_water(Scene& scene, double t_days);

/// The cells' colours at another time, ready to be shown: the two halves of
/// recolor_climate() and of update_water(), so that the slow one can run on
/// another thread.
struct ColorUpdate {
    struct Moment {
        double t_days = 0.0;
        std::optional<clouds::CloudField::Weather> weather;
    };
    std::vector<Rgba> colors;                    ///< of every cell, as Scene::colors (empty: no change)
    std::optional<Moment> moment;                ///< set by compute_climate_colors() and compute_moment()
    std::optional<double> water_days;            ///< set by compute_water()
    std::vector<std::uint32_t> sea_ice_changes;  ///< see procgen::PlanetCells
};
/// Nothing when recolor_climate() or update_water() would return false.
/// Meanwhile another thread may call apply_clouds() and clear_clouds() on the
/// scene, but neither replace it nor change its colours, moment or sea ice.
[[nodiscard]] std::optional<ColorUpdate> compute_climate_colors(const Scene& scene, double t_days,
                                                                std::optional<double> weather_days = std::nullopt);
[[nodiscard]] std::optional<ColorUpdate> compute_water(const Scene& scene, double t_days);
/// The same for set_moment(): it changes no colour.
[[nodiscard]] ColorUpdate compute_moment(const Scene& scene, double t_days,
                                         std::optional<double> weather_days = std::nullopt);
/// Puts them in the scene they were worked out for.
void apply_colors(Scene& scene, ColorUpdate update);

/// Rebuilds the cloud cells, and those of their rain, for time t, with the clouds' pattern drawn at
/// `weather_days` (see clouds::CloudField). Returns false when there are
/// no columns to put clouds over.
bool update_clouds(Scene& scene, double t_days, double weather_days);

/// The clouds of one moment, ready to be shown: the two halves of
/// update_clouds(), so that the slow one can run on another thread.
struct CloudUpdate : CloudFaces {
    procgen::PlanetCells::CloudCells cells;
    CloudFaces rain;  ///< as CloudLayer's
    CloudFaces high;  ///< as CloudLayer's
    std::array<std::uint32_t, clouds::kCloudGenusCount> genera{};  ///< as CloudLayer's
    double t_days = 0.0;
    double weather_days = 0.0;
};
/// Works out the clouds of time t; nothing when there are no columns to put
/// them over. Meanwhile another thread may call update_water(),
/// recolor_climate() and apply_colors() on the scene, but neither replace it nor apply_clouds().
/// `fade`: their faces fade from those of the scene's clouds, if it shows any
/// (CloudFace::before), and the list keeps the ones that go away.
[[nodiscard]] std::optional<CloudUpdate> compute_clouds(const Scene& scene, double t_days, double weather_days,
                                                        bool fade = false);
/// Puts them in the scene they were worked out for. Gives back what they
/// replace, cells and faces, for the caller to let go of where it costs it
/// least: at depth 14 that takes milliseconds.
CloudUpdate apply_clouds(Scene& scene, CloudUpdate update);
/// Gives the cloud and rain cells back to the air, until update_clouds().
void clear_clouds(Scene& scene);

}  // namespace sphorex::viewer
