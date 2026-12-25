// What the viewer makes before its window shows a deep planet: see
// deep_loading.hpp.
#include "deep_loading.hpp"

#include "deep_samples.hpp"
#include "ui.hpp"

#include <raylib.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <numbers>
#include <random>

namespace sphorex::viewer {

namespace {

/// What a DeepClimate takes to make, in the unit of planet_models_cost().
constexpr double kDeepClimateCost = 300.0;

/// The level of detail of the ground that tells land from sea for the heaps.
constexpr int kLandLevel = 10;

/// What make_base() takes, in the unit of planet_models_cost().
double base_cost(const Options& options) { return procgen::planet_models_cost(options.planet) + kDeepClimateCost; }

/// What carving the valleys takes, in that unit; 0 without them.
double valleys_cost(const procgen::PlanetConfig& config, const DeepParams& deep) {
    return deep.carved ? terrain::carve_valleys_cost(config.tectonics.planet_radius_km, deep.valleys) : 0.0;
}

/// Builds it, telling how long it took, and reporting into `progress`.
PlanetBase make_base(const Options& options, ProgressSpan progress) {
    PlanetBase out;
    out.config = options.planet;
    const double building = GetTime();
    const double models_cost = procgen::planet_models_cost(out.config);
    ProgressStages stages(progress, models_cost + kDeepClimateCost);
    out.models = procgen::build_planet_models(out.config, 0.0, nullptr, stages.next(nullptr, models_cost));
    const terrain::ColumnPlanet& planet = *out.models.climate_planet;
    (void)stages.next("deep climate", kDeepClimateCost);
    out.climate = std::make_shared<const procgen::DeepClimate>(out.models);
    out.star = out.models.star_system;
    out.clouds = out.models.clouds;
    out.seed = out.config.tectonics.seed;
    std::printf("deep planet: built in %.1f s; the sea at %.0f m on the plates' relief, over %.0f%% of the "
                "surface\n",
                GetTime() - building, planet.sea_level_km() * 1000.0, 100.0 * planet.ocean_fraction());
    return out;
}

/// Where the eye starts: at --stand, over the ground by deep.height_m,
/// looking along --look (or at the horizon). Without --stand, on dry land
/// drawn at random each time, but for pictures and timings (`still`), which
/// start at 20° N 10° E so as to be alike from one run to the next.
DeepCamera start_camera(const DeepWorld& world, const Options& options, bool still) {
    const double height = options.deep_params.height_m;
    DeepCamera camera = options.stand_deg ? world.stand((*options.stand_deg)[0], (*options.stand_deg)[1], height)
                        : still           ? world.stand(20.0, 10.0, height)
                                          : world.stand_anywhere(std::random_device{}(), height);
    if (options.look_deg) {
        camera.heading = (*options.look_deg)[0] * std::numbers::pi / 180.0;
        camera.pitch = (*options.look_deg)[1] * std::numbers::pi / 180.0;
    }
    return camera;
}

}  // namespace

WindowShape window_shape() {
    return {static_cast<double>(GetScreenWidth()) / std::max(1, GetScreenHeight()),
            static_cast<double>(GetRenderHeight())};
}

double ground_cost(const procgen::PlanetConfig& config, const DeepParams& deep) {
    return valleys_cost(config, deep) +
           (deep.rivers_m3s >= 0.0 ? procgen::deep_waters_cost(config, deep.river_params()) : 0.0);
}

DeepGround make_ground(const PlanetBase& base, const DeepParams& deep, ProgressSpan progress) {
    DeepGround out;
    progress.stage("deep ground");
    out.params = terrain::deep_terrain_params(base.config.tectonics, *base.models.climate_planet);
    deep.apply_to(out.params);
    const DeepBall ball({.radius = out.params.tectonics.planet_radius_km * 1000.0 + 1.0, .depth = deep.depth});
    const std::filesystem::path cache = deep_cache_folder(deep.cache);
    const double valleys = valleys_cost(base.config, deep);
    ProgressStages stages(progress, ground_cost(base.config, deep));
    if (deep.carved) {
        const double started = GetTime();
        const ProgressSpan carving = stages.next(nullptr, valleys);
        terrain::DeepValleysSource source{};
        out.valleys = terrain::carve_valleys(terrain::DeepTerrain(ball, out.params), deep.valleys, cache, &source, carving);
        const char* how = source == terrain::DeepValleysSource::Cache ? "read from the cache"
                          : source == terrain::DeepValleysSource::CarvedAndCached ? "carved and cached"
                                                                                  : "carved";
        std::printf("deep planet: valleys over %.1f million nodes, %s in %.1f s\n",
                    static_cast<double>(out.valleys->node_count()) / 1e6, how, GetTime() - started);
    }
    if (deep.rivers_m3s >= 0.0 && base.models.rivers) {
        const double started = GetTime();
        const terrain::DeepTerrain plain(ball, out.params, {}, {}, {}, out.valleys);
        const ProgressSpan laying = stages.next(nullptr, ground_cost(base.config, deep) - valleys);
        procgen::DeepWatersSource source{};
        out.waters = procgen::deep_waters(base.models, plain, deep.river_params(), cache, &source, laying);
        const char* how = source == procgen::DeepWatersSource::Cache ? "read from the cache"
                          : source == procgen::DeepWatersSource::LaidAndCached ? "laid out and cached"
                                                                               : "laid out";
        std::printf("deep planet: %zu stretches of rivers of %g m3/s or more and %zu lakes, %s in %.1f s\n",
                    out.waters->rivers().size(), deep.rivers_m3s, out.waters->lakes().size(), how,
                    GetTime() - started);
    }
    progress.report(1.0);
    return out;
}

std::unique_ptr<DeepWorld> make_world(const PlanetBase& base, const DeepGround& ground, const DeepParams& deep) {
    DeepWorldOptions options;
    options.depth = deep.depth;
    options.sky_m = deep.sky_m;
    options.pixels = deep.pixels;
    options.edits = deep.edits;
    options.pick_in_background = true;
    std::shared_ptr<const terrain::DeepCover> cover;
    if (deep.cover > 0.0) {
        cover = std::make_shared<const procgen::GroundCover>(
            base.climate,
            procgen::GroundCoverParams{.seed = base.seed,
                                       .planet_radius_m = ground.params.tectonics.planet_radius_km * 1000.0,
                                       .density = deep.cover});
    }
    return std::make_unique<DeepWorld>(ground.params, options,
                                       std::make_shared<const procgen::BiomeSurface>(
                                           base.climate, ground.params.tectonics.planet_radius_km * 1000.0),
                                       ground.waters,
                                       std::move(cover), ground.valleys);
}

std::unique_ptr<DeepClouds> make_sky(const PlanetBase& base, const DeepWorld& world, const Options& options,
                                     const DeepParams& deep) {
    if (!options.clouds || !base.clouds) return nullptr;
    // Over land the heaps follow the day: the ground the star warms makes them.
    const terrain::DeepTerrain& terrain = world.terrain();
    Daylight daylight{.star = [star = base.star](double t) { return star->star_direction(t); },
                      .day_days = base.star->solar_day_hours() / 24.0,
                      .land = [&terrain](const Vec3& dir) { return terrain.elevation(dir, kLandLevel) > 0.0; }};
    return std::make_unique<DeepClouds>(base.clouds, base.seed, world.ball(), terrain.sea_radius(),
                                        DeepCloudsOptions{.pixels = deep.cloud_pixels,
                                                          .pool = &world.pool(),
                                                          .falling = options.rain,
                                                          .heaps = deep.heaps,
                                                          .daylight = daylight});
}

bool still_of(const Options& options) {
    return options.benchmark_frames > 0 || options.deep_turns > 0 || options.fly_speed > 0.0 ||
           !options.screenshot.empty() || options.record_frames > 0;
}

Loaded load_planet(const Options& options, WindowShape window, ProgressSpan progress) {
    const DeepParams& deep = options.deep_params;
    const double base = base_cost(options);
    const double ground = ground_cost(options.planet, deep);
    ProgressStages stages(progress, base + ground + kWorldCost + kFirstPicksCost);
    Loaded out;
    out.base = make_base(options, stages.next(nullptr, base));
    out.ground = make_ground(out.base, deep, stages.next(nullptr, ground));
    (void)stages.next("world", kWorldCost);
    out.world = make_world(out.base, out.ground, deep);
    out.camera = start_camera(*out.world, options, still_of(options));
    if (!options.samples.empty()) {
        const surface::Biome biome =
            biome_named(options.samples)
                .value_or(out.base.climate->biome_at(out.camera.eye.normalized(),
                                                     out.world->terrain().elevation(out.camera.eye.normalized(), 0)));
        const std::size_t cells = set_samples(*out.world, out.camera, biome);
        std::printf("deep planet: samples of the %s, %zu cells\n", surface::to_string(biome), cells);
    }
    (void)stages.next("chunks in view", kFirstPicksCost);
    out.world->update(out.camera, window.aspect, window.pixels_high);
    progress.report(1.0);
    return out;
}

void draw_progress(const char* title, const Progress& progress) {
    const int w = std::min(520, GetScreenWidth() - 2 * kMargin);
    const char* stage = progress.stage();
    (void)draw_progress_box(title, stage[0] != '\0' ? stage : "starting", progress.fraction(),
                            (GetScreenWidth() - w) / 2, kMargin, w);
}

void draw_loading(const Progress& progress) {
    BeginDrawing();
    ClearBackground(BLACK);
    const int w = std::min(520, GetScreenWidth() - 2 * kMargin);
    const char* stage = progress.stage();
    (void)draw_progress_box("Making the planet", stage[0] != '\0' ? stage : "starting", progress.fraction(),
                            (GetScreenWidth() - w) / 2, GetScreenHeight() / 2 - 40, w);
    EndDrawing();
}

}  // namespace sphorex::viewer
