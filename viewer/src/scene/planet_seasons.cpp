// The time of the year on a deep planet's ground: see planet_seasons.hpp.
#include "scene/planet_seasons.hpp"

#include <cmath>

namespace sphorex::viewer {

namespace {

/// The times of the year the trees' leaves are taken at: some five days each.
constexpr double kTreeSteps = 72.0;
/// The sea's ice changes this many times a year.
constexpr double kIceSteps = 72.0;

}  // namespace

long ice_step(const SeasonMap& seasons, double t_days) {
    return std::lround(std::floor(year_share(t_days, seasons.year_days) * kIceSteps));
}

void freeze_sea(const procgen::DeepPlanet& planet, std::shared_ptr<const SeasonMap> seasons, long step) {
    if (step < 0) {
        planet.sea_ice->set({});
        return;
    }
    planet.sea_ice->set([map = std::move(seasons), share = (static_cast<double>(step) + 0.5) / kIceSteps](const Vec3& dir) {
        return map->ice_cover(dir, share);
    });
}

const SeasonMap& PlanetSeasons::make_map(const procgen::DeepPlanet& planet) {
    if (!map_) map_ = std::make_shared<const SeasonMap>(make_season_map(planet.models, *planet.climate));
    return *map_;
}

bool PlanetSeasons::dress_trees(const procgen::DeepPlanet& planet, DeepWorld& world, const Theme& theme,
                                const std::string& theme_name, double t_days) {
    if (!planet.leaves) return false;
    const bool bare = map_ && theme.has_bare_trees();
    const long step = bare ? std::lround(std::floor(t_days / map_->year_days * kTreeSteps)) : 0;
    const std::string of = bare ? theme_name + "/" + std::to_string(step) : "";
    if (of == trees_of_) return false;
    trees_of_ = of;
    if (bare) {
        set_time(t_days);
        planet.leaves->set([map = map_, theme, days = tree_days_](terrain::DeepMaterial leaves, const Vec3& dir,
                                                                  double elevation_m) {
            const auto turn = year_turn(days->load(), map->year_days);
            return theme.in_leaf(leaves, season_shares(map->at(dir), elevation_m, map->lapse_k_per_km, turn));
        });
    } else {
        planet.leaves->set({});
    }
    world.renew_trees();
    return true;
}

bool PlanetSeasons::freeze(const procgen::DeepPlanet& planet, DeepWorld& world, bool shown, double t_days) {
    if (!planet.sea_ice) return false;
    const bool ice = map_ && shown;
    const long step = ice ? ice_step(*map_, t_days) : -1;
    if (step == ice_step_ || (ice_step_ >= 0 && step >= 0 && world.store().pending() > 0)) return false;
    ice_step_ = step;
    freeze_sea(planet, map_, step);
    world.renew_ice();
    return true;
}

}  // namespace sphorex::viewer
