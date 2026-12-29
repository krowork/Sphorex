// Sphorex Viewer — the time of the year on a deep planet's ground: which of its
// trees have their leaves and where its sea is frozen, in steps, with what
// each was last made for. Those of another planet are another PlanetSeasons.
// Free of any windowing dependency.
#pragma once

#include "scene/deep_world.hpp"
#include "scene/seasons.hpp"
#include "scene/theme.hpp"

#include <sphorex/procgen/deep_planet.hpp>

#include <atomic>
#include <memory>
#include <string>
#include <utility>

namespace sphorex::viewer {

/// The step of the year (0 on) the sea's ice is in: it changes at each, and
/// its chunks are made again.
long ice_step(const SeasonMap& seasons, double t_days);
/// Gives the sea of a planet its ice in a step, half way through it; none
/// under 0. Its world has then to renew_ice() what it made before.
void freeze_sea(const procgen::DeepPlanet& planet, std::shared_ptr<const SeasonMap> seasons, long step);

/// The seasons of a planet: their map, and the trees and the ice made by it.
class PlanetSeasons {
public:
    /// Without a map yet, the trees with their leaves and the sea without ice.
    PlanetSeasons() = default;
    /// With the map (null: none yet) and the step of the ice that the planet has already.
    PlanetSeasons(std::shared_ptr<const SeasonMap> map, long ice_step) : map_(std::move(map)), ice_step_(ice_step) {}

    /// Null until make_map().
    [[nodiscard]] const std::shared_ptr<const SeasonMap>& map() const noexcept { return map_; }
    /// The map of the planet, made the first time: it must have a climate.
    const SeasonMap& make_map(const procgen::DeepPlanet& planet);

    /// The time (days) that the chunks made from now on have their trees by.
    void set_time(double t_days) { tree_days_->store(t_days); }

    /// All the trees with their leaves or bare, as the time of the year now
    /// has each: when the view changes for another. Between those, the chunks
    /// made as the eye moves have them by the time they are made at. True if
    /// the trees are made again.
    bool dress_trees(const procgen::DeepPlanet& planet, DeepWorld& world, const Theme& theme,
                     const std::string& theme_name, double t_days);
    /// The sea's ice (if `shown`) as the time of the year now has it, in
    /// steps: every chunk between two of them by the same time, so that they
    /// meet. While those of a step are being made, however fast the time goes,
    /// no other. True if the ice is made again.
    bool freeze(const procgen::DeepPlanet& planet, DeepWorld& world, bool shown, double t_days);

private:
    std::shared_ptr<const SeasonMap> map_;
    /// What the trees have their leaves by: the theme and the time of the
    /// year (empty: all have).
    std::string trees_of_;
    long ice_step_ = -1;  ///< of freeze(); -1: none
    /// The time, for the threads that make the trees.
    std::shared_ptr<std::atomic<double>> tree_days_ = std::make_shared<std::atomic<double>>(0.0);
};

}  // namespace sphorex::viewer
