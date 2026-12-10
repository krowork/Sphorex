#include "sphorex/procgen/planet_models.hpp"
#include "../detail.hpp"

#include <cmath>
#include <utility>

namespace sphorex::procgen {

namespace {

constexpr detail::Require require{"planet models"};

/// The terrain and its sea: the previous terrain when only the sea changed.
std::shared_ptr<const terrain::VoxelPlanet> build_terrain(const PlanetConfig& config, const PlanetModels* previous) {
    if (previous && same_terrain(previous->config, config)) {
        auto planet = std::make_shared<terrain::VoxelPlanet>(*previous->planet);
        planet->set_sea_level(config.voxels.sea);
        return planet;
    }
    return std::make_shared<const terrain::VoxelPlanet>(terrain::TectonicPlanet(config.tectonics), config.voxels);
}

/// Runs the ice age, which ends in its star system, climate and
/// precipitation. `same`: the previous planet has the same climate parameters.
void run_ice_age(PlanetModels& out, const PlanetModels* previous, bool same) {
    const PlanetConfig& config = out.config;
    std::shared_ptr<climate::Glaciation> glaciation;
    if (same && previous->glaciation && previous->glaciation->years() <= out.ice_age_years) {
        // Go on from the previous one.
        glaciation = std::make_shared<climate::Glaciation>(*previous->glaciation);
    } else {
        glaciation = std::make_shared<climate::Glaciation>(out.planet, *out.star_system, config.climate,
                                                           config.glacial, config.precipitation);
    }
    glaciation->advance(out.ice_age_years - glaciation->years());
    out.star_system.emplace(glaciation->star_params());
    out.climate = glaciation->shared_climate();
    out.precipitation = glaciation->shared_precipitation();
    out.glaciation = std::move(glaciation);
}

/// Solves the climate with its clouds. When only the sea moved, the previous
/// climate and clouds are a close starting point (same star, same
/// parameters): much faster.
void solve_climate(PlanetModels& out, const PlanetModels* previous) {
    const PlanetConfig& config = out.config;
    climate::CloudyClimate start;
    if (previous && !previous->glaciation) {
        PlanetConfig sea_only = previous->config;
        sea_only.voxels.sea = config.voxels.sea;
        if (same_climate(sea_only, config, false)) start = {previous->climate, previous->precipitation};
    }
    climate::CloudyClimate solved =
        climate::solve_cloudy_climate(*out.planet, *out.star_system, config.climate, config.precipitation,
                                      start.climate ? &start : nullptr);
    out.climate = std::move(solved.climate);
    out.precipitation = std::move(solved.precipitation);
}

/// The climate and its precipitation, or the ice age that ends in them: the
/// previous ones when nothing they depend on changed.
void build_climate(PlanetModels& out, const PlanetModels* previous) {
    const bool ice_age = out.ice_age_years > 0.0;
    const bool same = previous && same_climate(previous->config, out.config, ice_age);
    if (ice_age) {
        run_ice_age(out, previous, same);
    } else if (same && !previous->glaciation) {
        out.climate = previous->climate;
        out.precipitation = previous->precipitation;
    } else {
        solve_climate(out, previous);
    }
    // An ice age with the snowfall formula has no precipitation of its
    // own: solve one for its climate (not fed back).
    if (!out.precipitation) {
        out.precipitation =
            std::make_shared<const climate::Precipitation>(*out.climate, *out.star_system, out.config.precipitation);
    }
}

/// Takes the water of the ice sheets from the sea (the climate stays the one
/// of the higher sea). The sea moves in whole shells: a drop under half a
/// shell leaves it where it was.
void lower_sea(PlanetModels& out) {
    if (!out.glaciation || !(out.glaciation->sea_level_change_m() < 0.0)) return;
    auto lowered = std::make_shared<terrain::VoxelPlanet>(*out.planet);
    lowered->set_sea_level(
        terrain::SeaLevel::at_elevation(out.planet->sea_level_km() + out.glaciation->sea_level_change_m() / 1000.0));
    out.planet = std::move(lowered);
}

/// The clouds of the precipitation, drawn from the planet's seed: the
/// previous ones when nothing they depend on changed.
void build_clouds(PlanetModels& out, const PlanetModels* previous) {
    const PlanetConfig& config = out.config;
    if (previous && previous->precipitation == out.precipitation &&
        previous->config.tectonics.seed == config.tectonics.seed && previous->config.clouds == config.clouds) {
        out.clouds = previous->clouds;
    } else {
        out.clouds = std::make_shared<const climate::CloudField>(out.climate, out.precipitation, config.clouds,
                                                                 config.tectonics.seed);
    }
}

/// The rivers of the precipitation on this planet: the previous ones when
/// the precipitation is the same (then so are the land and sea). They run on
/// the previous planet, so it takes the place of the copy just made:
/// PlanetCells checks that both are the same planet.
void build_rivers(PlanetModels& out, const PlanetModels* previous) {
    if (previous && previous->precipitation == out.precipitation && previous->config.rivers == out.config.rivers) {
        out.planet = previous->planet;
        out.rivers = previous->rivers;
    } else {
        out.rivers = std::make_shared<const climate::Rivers>(out.planet, out.climate, out.precipitation, out.config.rivers);
    }
}

}  // namespace

PlanetModels build_planet_models(const PlanetConfig& config, double ice_age_years, const PlanetModels* previous) {
    require(std::isfinite(ice_age_years) && ice_age_years >= 0.0, "ice_age_years must not be negative");
    if (previous && !previous->planet) previous = nullptr;
    PlanetModels out;
    out.config = config;
    out.ice_age_years = ice_age_years;
    out.planet = build_terrain(config, previous);
    out.star_system.emplace(config.star_system, config.tectonics.seed);
    build_climate(out, previous);
    lower_sea(out);
    build_clouds(out, previous);
    build_rivers(out, previous);
    return out;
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
    // the rivers (they follow the climate, not the other way round), and the
    // ice age's when there is none.
    PlanetConfig c = a;
    c.clouds = b.clouds;
    c.rivers = b.rivers;
    if (!ice_age) c.glacial = b.glacial;
    return c == b;
}

}  // namespace sphorex::procgen
