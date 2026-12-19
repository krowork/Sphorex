#include "sphorex/procgen/planet_models.hpp"
#include "../detail.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sphorex::procgen {

namespace {

constexpr detail::Require require{"planet models"};

/// What each model takes (see planet_models_cost()), as measured: the terrain,
/// the rivers and the biomes grow with the columns; the climate with the cells
/// of its own mesh, and an ice age with its steps, each a climate with its
/// clouds (the first one when it begins).
struct ModelCosts {
    double terrain = 0.0;
    double climate = 0.0;
    double ice_age_steps = 0.0;  ///< of which the first is solved before them
    double clouds = 0.0;
    double rivers = 0.0;
    double biomes = 0.0;

    [[nodiscard]] double total() const { return terrain + climate + clouds + rivers + biomes; }
};

ModelCosts model_costs(const PlanetConfig& config, double ice_age_years) {
    const double thousand_columns = 48.0 * std::ldexp(1.0, std::max(0, config.voxels.grid.depth)) / 1000.0;
    const double climate_cells = std::ldexp(1.0, config.climate.grid_depth - 5);
    ModelCosts costs;
    costs.terrain = 0.3 * thousand_columns;
    if (ice_age_years > 0.0 && config.glacial.step_years > 0.0) {
        costs.ice_age_steps = std::ceil(ice_age_years / config.glacial.step_years) + 1.0;
        costs.climate = 1'170.0 * climate_cells * costs.ice_age_steps;
    } else {
        costs.climate = 2'750.0 * climate_cells;
    }
    costs.clouds = 5.0;
    costs.rivers = 0.5 * thousand_columns;
    costs.biomes = 0.5 * thousand_columns;
    return costs;
}

/// What changed since the planet before (All without one).
Affects changes_since(const PlanetModels* previous, const PlanetConfig& config) {
    return previous ? changed(previous->config, config) : Affects::All;
}

/// The terrain under the configuration's sea: the previous one when neither
/// changed, its terrain under another sea when only the sea did.
void build_terrain(PlanetModels& out, const PlanetModels* previous, Affects changes) {
    const PlanetConfig& config = out.config;
    if (previous && !any(changes & (Affects::Terrain | Affects::Sea))) {
        out.climate_planet = previous->climate_planet;
    } else if (previous && !any(changes & Affects::Terrain)) {
        out.climate_planet = std::make_shared<const terrain::VoxelPlanet>(previous->climate_planet->with_sea_level(config.sea));
    } else {
        out.climate_planet = std::make_shared<const terrain::VoxelPlanet>(terrain::TectonicPlanet(config.tectonics),
                                                                          config.voxels, config.sea);
    }
    out.planet = out.climate_planet;
}

/// The star system of the configuration: the previous one when it is that
/// (and not one an ice age moved on).
void build_star(PlanetModels& out, const PlanetModels* previous, Affects changes) {
    if (previous && !previous->glaciation && !any(changes & Affects::Star)) {
        out.star_system = previous->star_system;
    } else {
        out.star_system = std::make_shared<const star::StarSystem>(out.config.star_system, out.config.tectonics.seed);
    }
}

/// Runs the ice age, which ends in its star system and climate. `same`: the
/// previous planet has the same climate parameters.
void run_ice_age(PlanetModels& out, const PlanetModels* previous, bool same, ProgressSpan progress, double steps) {
    const PlanetConfig& config = out.config;
    std::shared_ptr<surface::Glaciation> glaciation;
    if (same && previous->glaciation && previous->glaciation->years() <= out.ice_age_years) {
        // Go on from the previous one.
        glaciation = std::make_shared<surface::Glaciation>(*previous->glaciation);
    } else {
        glaciation = std::make_shared<surface::Glaciation>(out.climate_planet, *out.star_system, config.climate,
                                                           config.glacial, config.precipitation, config.clouds);
    }
    // The first step was solved as it began (or before, by the previous one).
    const double first = steps > 1.0 ? 1.0 / steps : 0.0;
    progress.report(first);
    glaciation->advance(out.ice_age_years - glaciation->years(), progress.part(first, 1.0));
    out.star_system = glaciation->shared_star();
    out.climate = glaciation->climate();
    out.glaciation = std::move(glaciation);
}

/// Solves the climate with its clouds. When only the sea moved, or the
/// clouds' genera, the previous climate and clouds are a close starting
/// point (same terrain, star and parameters): much faster.
void solve_climate(PlanetModels& out, const PlanetModels* previous, Affects changes) {
    const PlanetConfig& config = out.config;
    climate::SurfaceClimate start;
    if (previous && !previous->glaciation && !any(changes & (Affects::Terrain | Affects::Star | Affects::Climate))) {
        start = previous->climate;
    }
    out.climate = clouds::solve_cloudy_climate(*out.climate_planet, *out.star_system, config.climate,
                                               config.precipitation, start, {}, config.clouds);
}

/// The climate, or the ice age that ends in it: the previous one when nothing
/// it depends on changed.
void build_climate(PlanetModels& out, const PlanetModels* previous, Affects changes, ProgressSpan progress,
                   double steps) {
    const bool ice_age = out.ice_age_years > 0.0;
    const bool same = previous && !any(changes & climate_inputs(ice_age));
    if (ice_age) {
        run_ice_age(out, previous, same, progress, steps);
    } else if (same && !previous->glaciation) {
        out.climate = previous->climate;
    } else {
        solve_climate(out, previous, changes);
    }
}

/// Takes the water of the ice sheets from the sea (the climate stays the one
/// of the higher sea). The sea moves in whole shells: a drop under half a
/// shell leaves it where it was.
void lower_sea(PlanetModels& out) {
    if (!out.glaciation || !(out.glaciation->sea_level_change_m() < 0.0)) return;
    const double sea_km = out.climate_planet->sea_level_km() + out.glaciation->sea_level_change_m() / 1000.0;
    out.planet = std::make_shared<const terrain::VoxelPlanet>(
        out.climate_planet->with_sea_level(terrain::SeaLevel::at_elevation(sea_km)));
}

/// The clouds of the climate, drawn from the planet's seed: the
/// previous ones when nothing they depend on changed.
void build_clouds(PlanetModels& out, const PlanetModels* previous, Affects changes) {
    const PlanetConfig& config = out.config;
    if (previous && previous->climate == out.climate && !any(changes & Affects::Clouds)) {
        out.clouds = previous->clouds;
    } else {
        out.clouds = std::make_shared<const clouds::CloudField>(out.climate, config.clouds, config.tectonics.seed);
    }
}

/// The rivers of the climate on this planet: the previous ones when the climate
/// is the same (then so are the land and sea).
void build_rivers(PlanetModels& out, const PlanetModels* previous, Affects changes) {
    if (previous && previous->climate == out.climate && !any(changes & Affects::Rivers)) {
        out.rivers = previous->rivers;
    } else {
        out.rivers = std::make_shared<const surface::Rivers>(out.planet, out.climate, out.config.rivers,
                                                             out.config.precipitation.snow);
    }
}

/// The biomes of the climate on this planet, with the rivers' evaporation:
/// the previous ones when neither changed.
void build_biomes(PlanetModels& out, const PlanetModels* previous, Affects changes) {
    if (previous && previous->climate == out.climate && !any(changes & Affects::Biomes)) {
        out.biomes = previous->biomes;
    } else {
        out.biomes = std::make_shared<const surface::Biomes>(*out.planet, out.climate,
                                                             out.config.rivers.pet_mm_per_day_per_k);
    }
}

/// The moon of the planet's star system (the one after the ice age), if it
/// can stay: the previous one when neither changed.
void build_moon(PlanetModels& out, const PlanetModels* previous, Affects changes) {
    if (previous && previous->star_system == out.star_system && !any(changes & Affects::Moon)) {
        out.moon_fate = previous->moon_fate;
        out.moon = previous->moon;
        return;
    }
    const PlanetConfig& config = out.config;
    out.moon_fate = star::moon_fate(config.moon, *out.star_system, config.tectonics.planet_radius_km);
    if (out.moon_fate == star::MoonFate::Kept) {
        out.moon = std::make_shared<const star::Moon>(config.moon, *out.star_system, config.tectonics.planet_radius_km,
                                                      config.tectonics.seed);
    }
}

}  // namespace

PlanetModels build_planet_models(const PlanetConfig& config, double ice_age_years, const PlanetModels* previous,
                                 ProgressSpan progress) {
    require(std::isfinite(ice_age_years) && ice_age_years >= 0.0, "ice_age_years must not be negative");
    if (previous && !previous->planet) previous = nullptr;
    const Affects changes = changes_since(previous, config);
    const ModelCosts costs = model_costs(config, ice_age_years);
    ProgressStages stages(progress, costs.total());
    PlanetModels out;
    out.config = config;
    out.ice_age_years = ice_age_years;
    stages.next("terrain", costs.terrain);
    build_terrain(out, previous, changes);
    build_star(out, previous, changes);
    const ProgressSpan climate = stages.next(ice_age_years > 0.0 ? "ice age" : "climate", costs.climate);
    build_climate(out, previous, changes, climate, costs.ice_age_steps);
    build_moon(out, previous, changes);
    lower_sea(out);
    stages.next("clouds", costs.clouds);
    build_clouds(out, previous, changes);
    stages.next("rivers", costs.rivers);
    build_rivers(out, previous, changes);
    stages.next("biomes", costs.biomes);
    build_biomes(out, previous, changes);
    progress.report(1.0);
    return out;
}

double planet_models_cost(const PlanetConfig& config, double ice_age_years) {
    return model_costs(config, ice_age_years).total();
}

bool same_terrain(const PlanetConfig& a, const PlanetConfig& b) {
    return !any(changed(a, b) & Affects::Terrain);
}

bool same_climate(const PlanetConfig& a, const PlanetConfig& b, bool ice_age) {
    return !any(changed(a, b) & climate_inputs(ice_age));
}

}  // namespace sphorex::procgen
