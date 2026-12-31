#include "sphorex/procgen/deep_planet.hpp"

#include "sphorex/procgen/deep_surface.hpp"
#include "sphorex/procgen/ground_cover.hpp"

#include "piece_models.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace sphorex::procgen {

namespace {

/// What a DeepClimate, and the terrain once its valleys and waters are made,
/// take, in the unit of planet_models_cost().
constexpr double kDeepClimateCost = 20.0;
constexpr double kTerrainCost = 5.0;

double valleys_cost(const PlanetConfig& planet, const DeepPlanetConfig& deep) {
    return deep.carved ? terrain::carve_valleys_cost(planet.tectonics.planet_radius_km, deep.valleys) : 0.0;
}

bool has_rivers(const DeepPlanetConfig& deep) { return deep.rivers.min_discharge_m3s >= 0.0; }

double waters_cost(const PlanetConfig& planet, const DeepPlanetConfig& deep) {
    return has_rivers(deep) ? deep_waters_cost(planet, deep.rivers) : 0.0;
}

/// Those of the models of the trees, from nothing.
double pieces_cost(const DeepPlanetConfig& deep, double cell_m) {
    if (deep.cover <= 0.0 || cell_m >= PieceModels::kModelledM) return 0.0;
    const double finer = 0.08 / std::max(cell_m, PieceModels::kFinestM);
    return 8000.0 * finer * finer * finer;
}
double pieces_cost(const PlanetConfig& planet, const DeepPlanetConfig& deep) {
    return pieces_cost(deep, DeepBall({.radius = planet.tectonics.planet_radius_km * 1000.0 + 1.0, .depth = deep.depth}).shell_thickness());
}

/// Whether the models of `previous` are those of this configuration.
bool same_models(const PlanetConfig& planet, const DeepPlanet* previous) {
    return previous && previous->climate && previous->models.config == planet;
}

double models_cost(const PlanetConfig& planet, const DeepPlanet* previous) {
    return same_models(planet, previous) ? 0.0 : planet_models_cost(planet);
}

double seconds_since(std::chrono::steady_clock::time_point then) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - then).count();
}

}  // namespace

bool same_ground(const DeepPlanetConfig& a, const DeepPlanetConfig& b) {
    DeepPlanetConfig rest = a;
    if (!a.carved && !b.carved) rest.valleys = b.valleys;
    if (!a.rocks && !b.rocks) rest.geology = b.geology;
    if (!has_rivers(a) && !has_rivers(b)) rest.rivers = b.rivers;
    return rest == b;
}

terrain::DeepTerrainParams deep_terrain_params(const PlanetModels& models, const DeepPlanetConfig& deep) {
    terrain::DeepTerrainParams out = terrain::deep_terrain_params(models.config.tectonics, *models.climate_planet);
    out.tectonic_spacing_km = deep.tectonic_spacing_km;
    out.detail_wavelength_m = deep.detail_wavelength_m;
    out.detail_amplitude_m = deep.detail_amplitude_m;
    out.detail_gain = deep.detail_gain;
    out.mountains = deep.mountains;
    out.regions = deep.regions;
    out.caves = deep.caves;
    if (deep.rocks) out.geology = deep.geology;
    return out;
}

DeepPlanet build_deep_planet(const PlanetConfig& planet, const DeepPlanetConfig& deep,
                             const std::filesystem::path& cache, const DeepPlanet* previous, ProgressSpan progress,
                             const DeepPlanetParts& parts) {
    using Clock = std::chrono::steady_clock;
    DeepPlanet out;
    out.config = deep;
    ProgressStages stages(progress, deep_planet_cost(planet, deep, previous));
    if (same_models(planet, previous)) {
        out.models = previous->models;
        out.climate = previous->climate;
    } else {
        const Clock::time_point started = Clock::now();
        out.models = build_planet_models(planet, 0.0, previous ? &previous->models : nullptr,
                                         stages.next(nullptr, models_cost(planet, previous)));
        (void)stages.next("deep climate", kDeepClimateCost);
        out.climate = std::make_shared<const DeepClimate>(out.models);
        out.report.models_s = seconds_since(started);
    }

    const terrain::DeepTerrainParams params = deep_terrain_params(out.models, deep);
    const double sea_radius_m = params.tectonics.planet_radius_km * 1000.0;
    // The ground the water runs over needs no sky.
    const DeepBall bare({.radius = sea_radius_m + 1.0, .depth = deep.depth});
    if (deep.carved) {
        const Clock::time_point started = Clock::now();
        const ProgressSpan carving = stages.next("deep ground", valleys_cost(planet, deep));
        out.valleys = terrain::carve_valleys(terrain::DeepTerrain(bare, params), deep.valleys, cache,
                                             &out.report.valleys_source, carving);
        out.report.valleys_s = seconds_since(started);
    }
    if (has_rivers(deep)) {
        const Clock::time_point started = Clock::now();
        const ProgressSpan laying = stages.next("deep ground", waters_cost(planet, deep));
        const terrain::DeepTerrain plain(bare, params, {}, {}, {}, out.valleys);
        out.waters = deep_waters(out.models, plain, deep.rivers, cache, &out.report.waters_source, laying);
        out.report.waters_s = seconds_since(started);
    }

    (void)stages.next("deep terrain", kTerrainCost);
    std::shared_ptr<const terrain::DeepSurface> surface = std::make_shared<const BiomeSurface>(out.climate, sea_radius_m);
    if (parts.surface) surface = parts.surface(out, std::move(surface));
    std::shared_ptr<const terrain::DeepCover> cover;
    out.leaves = std::make_shared<TreeLeaves>();
    out.sea_ice = std::make_shared<terrain::SeaIce>();
    if (deep.cover > 0.0) {
        const Clock::time_point started = Clock::now();
        const auto over = std::make_shared<const GroundCover>(
            out.climate,
            GroundCoverParams{.seed = planet.tectonics.seed, .planet_radius_m = sea_radius_m, .density = deep.cover,
                              .leaf_gaps = bare.shell_thickness() <= kGapsCellM, .cell_m = bare.shell_thickness()},
            parts.pieces, out.leaves);
        over->prepare(cache, stages.next("deep trees", pieces_cost(deep, bare.shell_thickness())));
        out.report.pieces_s = seconds_since(started);
        cover = over;
    }
    if (parts.cover) cover = parts.cover(out, std::move(cover));
    out.terrain = std::make_shared<const terrain::DeepTerrain>(
        DeepBall({.radius = sea_radius_m + deep.sky_m, .depth = deep.depth}), params,
        std::move(surface), out.waters, std::move(cover), out.valleys, out.sea_ice);
    progress.report(1.0);
    return out;
}

double deep_planet_cost(const PlanetConfig& planet, const DeepPlanetConfig& deep, const DeepPlanet* previous) {
    const double models = models_cost(planet, previous);
    return models + (models > 0.0 ? kDeepClimateCost : 0.0) + valleys_cost(planet, deep) + waters_cost(planet, deep) +
           pieces_cost(planet, deep) + kTerrainCost;
}

}  // namespace sphorex::procgen
