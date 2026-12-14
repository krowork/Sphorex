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
        costs.climate = 85.0 * climate_cells * costs.ice_age_steps;
    } else {
        costs.climate = 200.0 * climate_cells;
    }
    costs.clouds = 5.0;
    costs.rivers = 0.5 * thousand_columns;
    costs.biomes = 0.5 * thousand_columns;
    return costs;
}

/// The terrain and its sea: the previous terrain when only the sea changed.
std::shared_ptr<const terrain::VoxelPlanet> build_terrain(const PlanetConfig& config, const PlanetModels* previous) {
    if (previous && same_terrain(previous->config, config)) {
        return std::make_shared<const terrain::VoxelPlanet>(previous->planet->with_sea_level(config.voxels.sea));
    }
    return std::make_shared<const terrain::VoxelPlanet>(terrain::TectonicPlanet(config.tectonics), config.voxels);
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
        glaciation = std::make_shared<surface::Glaciation>(out.planet, *out.star_system, config.climate,
                                                           config.glacial, config.precipitation, config.clouds);
    }
    // The first step was solved as it began (or before, by the previous one).
    const double first = steps > 1.0 ? 1.0 / steps : 0.0;
    progress.report(first);
    glaciation->advance(out.ice_age_years - glaciation->years(), progress.part(first, 1.0));
    out.star_system.emplace(glaciation->star_params());
    out.climate = glaciation->cloudy_climate();
    if (!out.climate) {
        // An ice age with the snowfall formula has no precipitation of its
        // own: solve one for its climate (not fed back).
        out.climate = {glaciation->shared_climate(),
                       std::make_shared<const climate::Precipitation>(glaciation->climate(), *out.star_system,
                                                                      config.precipitation)};
    }
    out.glaciation = std::move(glaciation);
}

/// Solves the climate with its clouds. When only the sea moved, the previous
/// climate and clouds are a close starting point (same star, same
/// parameters): much faster.
void solve_climate(PlanetModels& out, const PlanetModels* previous) {
    const PlanetConfig& config = out.config;
    clouds::CloudyClimate start;
    if (previous && !previous->glaciation) {
        PlanetConfig sea_only = previous->config;
        sea_only.voxels.sea = config.voxels.sea;
        // So are they when only the clouds' kinds changed.
        sea_only.clouds = config.clouds;
        if (same_climate(sea_only, config, false)) start = previous->climate;
    }
    out.climate = clouds::solve_cloudy_climate(*out.planet, *out.star_system, config.climate, config.precipitation,
                                                start, {}, config.clouds);
}

/// The climate, or the ice age that ends in it: the previous one when nothing
/// it depends on changed.
void build_climate(PlanetModels& out, const PlanetModels* previous, ProgressSpan progress, double steps) {
    const bool ice_age = out.ice_age_years > 0.0;
    const bool same = previous && same_climate(previous->config, out.config, ice_age);
    if (ice_age) {
        run_ice_age(out, previous, same, progress, steps);
    } else if (same && !previous->glaciation) {
        out.climate = previous->climate;
    } else {
        solve_climate(out, previous);
    }
}

/// Takes the water of the ice sheets from the sea (the climate stays the one
/// of the higher sea). The sea moves in whole shells: a drop under half a
/// shell leaves it where it was.
void lower_sea(PlanetModels& out) {
    if (!out.glaciation || !(out.glaciation->sea_level_change_m() < 0.0)) return;
    const double sea_km = out.planet->sea_level_km() + out.glaciation->sea_level_change_m() / 1000.0;
    out.planet = std::make_shared<const terrain::VoxelPlanet>(
        out.planet->with_sea_level(terrain::SeaLevel::at_elevation(sea_km)));
}

/// The clouds of the climate, drawn from the planet's seed: the
/// previous ones when nothing they depend on changed.
void build_clouds(PlanetModels& out, const PlanetModels* previous) {
    const PlanetConfig& config = out.config;
    if (previous && previous->climate == out.climate &&
        previous->config.tectonics.seed == config.tectonics.seed && previous->config.clouds == config.clouds) {
        out.clouds = previous->clouds;
    } else {
        out.clouds = std::make_shared<const clouds::CloudField>(out.climate, config.clouds, config.tectonics.seed);
    }
}

/// The rivers of the climate on this planet: the previous ones when the climate
/// is the same (then so are the land and sea).
void build_rivers(PlanetModels& out, const PlanetModels* previous) {
    if (previous && previous->climate == out.climate && previous->config.rivers == out.config.rivers) {
        out.rivers = previous->rivers;
    } else {
        out.rivers = std::make_shared<const surface::Rivers>(out.planet, out.climate, out.config.rivers);
    }
}

/// The biomes of the climate on this planet, reused as the rivers are.
void build_biomes(PlanetModels& out, const PlanetModels* previous) {
    if (previous && previous->climate == out.climate) {
        out.biomes = previous->biomes;
    } else {
        out.biomes = std::make_shared<const surface::Biomes>(*out.planet, out.climate);
    }
}

/// The moon of the planet's star system (the one after the ice age), if it can stay.
void build_moon(PlanetModels& out) {
    const PlanetConfig& config = out.config;
    out.moon_fate = star::moon_fate(config.moon, *out.star_system, config.tectonics.planet_radius_km);
    if (out.moon_fate == star::MoonFate::Kept) {
        out.moon.emplace(config.moon, *out.star_system, config.tectonics.planet_radius_km, config.tectonics.seed);
    }
}

}  // namespace

PlanetModels build_planet_models(const PlanetConfig& config, double ice_age_years, const PlanetModels* previous,
                                 ProgressSpan progress) {
    require(std::isfinite(ice_age_years) && ice_age_years >= 0.0, "ice_age_years must not be negative");
    if (previous && !previous->planet) previous = nullptr;
    const ModelCosts costs = model_costs(config, ice_age_years);
    ProgressStages stages(progress, costs.total());
    PlanetModels out;
    out.config = config;
    out.ice_age_years = ice_age_years;
    stages.next("terrain", costs.terrain);
    out.planet = build_terrain(config, previous);
    out.star_system.emplace(config.star_system, config.tectonics.seed);
    const ProgressSpan climate = stages.next(ice_age_years > 0.0 ? "ice age" : "climate", costs.climate);
    build_climate(out, previous, climate, costs.ice_age_steps);
    build_moon(out);
    lower_sea(out);
    stages.next("clouds", costs.clouds);
    build_clouds(out, previous);
    stages.next("rivers", costs.rivers);
    build_rivers(out, previous);
    stages.next("biomes", costs.biomes);
    build_biomes(out, previous);
    progress.report(1.0);
    return out;
}

double planet_models_cost(const PlanetConfig& config, double ice_age_years) {
    return model_costs(config, ice_age_years).total();
}

bool same_terrain(const PlanetConfig& a, const PlanetConfig& b) {
    // The plates and the vertical mapping; the sea only floods the terrain.
    terrain::VoxelPlanetParams voxels = a.voxels;
    voxels.sea = b.voxels.sea;
    return a.tectonics == b.tectonics && voxels == b.voxels;
}

bool same_climate(const PlanetConfig& a, const PlanetConfig& b, bool ice_age) {
    // The climate depends on the land and the sea, the star and its own
    // parameters: on every planet parameter but the looks of the clouds and
    // the rivers (they follow the climate, not the other way round), the moon
    // (it raises no tides here) and the ice age's when there is none. Of the
    // clouds, it depends on what makes their genera, which shade and warm it.
    PlanetConfig c = a;
    c.moon = b.moon;
    c.clouds = b.clouds;
    c.clouds.lowest_base_km = a.clouds.lowest_base_km;
    c.clouds.water_content_g_m3 = a.clouds.water_content_g_m3;
    c.clouds.high_depth_km = a.clouds.high_depth_km;
    c.clouds.genus_feedback = a.clouds.genus_feedback;
    c.rivers = b.rivers;
    if (!ice_age) c.glacial = b.glacial;
    return c == b;
}

}  // namespace sphorex::procgen
