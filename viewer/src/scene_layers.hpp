// Sphorex Viewer — what changes in a scene with the time: the climate colours,
// the clouds and their rain, and the ice on the water. See SceneUpdater for
// when to call them.
#pragma once

#include "scene.hpp"

#include <optional>

namespace sphorex::viewer {

/// Sets the moment the climate colours and describe_cell() show: the season
/// of time t, with the storms of `weather_days` if given.
void set_moment(Scene& scene, double t_days, std::optional<double> weather_days = std::nullopt);
/// Recolours the cells for time t when the colour mode follows the climate:
/// updates SceneCell::color and Scene::colors. Returns false (and changes no
/// colour) otherwise. Sets the moment (set_moment()) either way.
bool recolor_climate(Scene& scene, double t_days, std::optional<double> weather_days = std::nullopt);

/// Rebuilds the cloud cells, and those of their rain, for time t, with the clouds' pattern drawn at
/// `weather_days` (see climate::CloudField). Returns false when there are
/// no columns to put clouds over.
bool update_clouds(Scene& scene, double t_days, double weather_days);

/// The clouds of one moment, ready to be shown: the two halves of
/// update_clouds(), so that the slow one can run on another thread.
struct CloudUpdate : CellSoup {
    procgen::PlanetCells::CloudCells cells;
    CellSoup rain;  ///< as CloudLayer's
    double t_days = 0.0;
    double weather_days = 0.0;
};
/// Works out the clouds of time t; nothing when there are no columns to put
/// them over. Meanwhile another thread may call update_water() and
/// recolor_climate() on the scene, but neither replace it nor apply_clouds().
[[nodiscard]] std::optional<CloudUpdate> compute_clouds(const Scene& scene, double t_days, double weather_days);
/// Puts them in the scene they were worked out for.
void apply_clouds(Scene& scene, CloudUpdate update);
/// Gives the cloud and rain cells back to the air, until update_clouds().
void clear_clouds(Scene& scene);

/// Sets the sea ice of time t and recolours the top sea cells and the river
/// and lake cells (they freeze and thaw). Returns false (and changes
/// nothing) when there are none.
bool update_water(Scene& scene, double t_days);

}  // namespace sphorex::viewer
