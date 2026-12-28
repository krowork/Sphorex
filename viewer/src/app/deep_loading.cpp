// What the viewer makes before its window shows a deep planet: see
// deep_loading.hpp.
#include "app/deep_loading.hpp"

#include "scene/deep_controls.hpp"
#include "scene/deep_samples.hpp"
#include "scene/extension.hpp"
#include "ui/ui.hpp"

#include <raylib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <numbers>
#include <random>
#include <utility>

namespace sphorex::viewer {

namespace {

/// The level of detail of the ground that tells land from sea for the heaps.
constexpr int kLandLevel = 10;

/// The hour at the start, unless --time says when.
constexpr double kStartHour = 10.0;
/// The sea's ice changes this many times a year.
constexpr double kIceSteps = 72.0;

/// Tells what the planet is like, and how long its parts took.
void tell(const procgen::DeepPlanet& planet) {
    const procgen::DeepPlanetReport& report = planet.report;
    if (report.models_s > 0.0) {
        const terrain::ColumnPlanet& columns = *planet.models.climate_planet;
        std::printf("deep planet: built in %.1f s; the sea at %.0f m on the plates' relief, over %.0f%% of the "
                    "surface\n",
                    report.models_s, columns.sea_level_km() * 1000.0, 100.0 * columns.ocean_fraction());
    }
    if (planet.valleys) {
        using Source = terrain::DeepValleysSource;
        const char* how = report.valleys_source == Source::Cache             ? "read from the cache"
                          : report.valleys_source == Source::CarvedAndCached ? "carved and cached"
                                                                             : "carved";
        std::printf("deep planet: valleys over %.1f million nodes, %s in %.1f s\n",
                    static_cast<double>(planet.valleys->node_count()) / 1e6, how, report.valleys_s);
    }
    if (planet.waters) {
        using Source = procgen::DeepWatersSource;
        const char* how = report.waters_source == Source::Cache           ? "read from the cache"
                          : report.waters_source == Source::LaidAndCached ? "laid out and cached"
                                                                          : "laid out";
        std::printf("deep planet: %zu stretches of rivers of %g m3/s or more and %zu lakes, %s in %.1f s\n",
                    planet.waters->rivers().size(), planet.config.rivers.min_discharge_m3s,
                    planet.waters->lakes().size(), how, report.waters_s);
    }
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

procgen::DeepPlanet make_planet(const procgen::PlanetConfig& config, const DeepParams& deep,
                                const procgen::DeepPlanet* previous, ProgressSpan progress) {
    procgen::DeepPlanet planet =
        procgen::build_deep_planet(config, deep.ground, deep_cache_folder(deep.cache), previous, progress,
                                   extension().parts);
    tell(planet);
    return planet;
}

std::unique_ptr<DeepWorld> make_world(const procgen::DeepPlanet& planet, const DeepParams& deep) {
    return std::make_unique<DeepWorld>(
        planet.terrain, DeepWorldOptions{.pixels = deep.pixels, .edits = deep.edits, .pick_in_background = true});
}

std::unique_ptr<DeepClouds> make_sky(const procgen::DeepPlanet& planet, const DeepWorld& world, const Options& options,
                                     const DeepParams& deep) {
    const procgen::PlanetModels& models = planet.models;
    if (!options.clouds || !models.clouds) return nullptr;
    // Over land the heaps follow the day: the ground the star warms makes them.
    const terrain::DeepTerrain& terrain = world.terrain();
    Daylight daylight{.star = [star = models.star_system](double t) { return star->star_direction(t); },
                      .day_days = models.star_system->solar_day_hours() / 24.0,
                      .land = [&terrain](const Vec3& dir) { return terrain.elevation(dir, kLandLevel) > 0.0; }};
    return std::make_unique<DeepClouds>(models.clouds, models.config.tectonics.seed, world.ball(),
                                        terrain.sea_radius(),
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

Loaded load_planet(const Options& options, WindowShape window, ProgressSpan progress) {
    const DeepParams& deep = options.deep_params;
    const double planet = procgen::deep_planet_cost(options.planet, deep.ground);
    ProgressStages stages(progress, planet + kWorldCost + kFirstPicksCost);
    Loaded out;
    out.planet = make_planet(options.planet, deep, nullptr, stages.next(nullptr, planet));
    (void)stages.next("world", kWorldCost);
    out.world = make_world(out.planet, deep);
    out.camera = start_camera(*out.world, options, still_of(options));
    if (!options.samples.empty()) {
        const surface::Biome biome =
            biome_named(options.samples)
                .value_or(out.planet.climate->biome_at(out.camera.eye.normalized(),
                                                     out.world->terrain().elevation(out.camera.eye.normalized(), 0)));
        const std::size_t cells = set_samples(*out.world, out.camera, biome);
        std::printf("deep planet: samples of the %s, %zu cells\n", surface::to_string(biome), cells);
    }
    out.t_days = options.time_set
                     ? options.time_days
                     : time_at_hour(*out.planet.models.star_system, options.time_days, out.camera.eye, kStartHour);
    if (deep.view.sea_ice && out.planet.models.climate && out.planet.climate) {
        out.seasons = std::make_shared<const SeasonMap>(make_season_map(out.planet.models, *out.planet.climate));
        out.ice_step = ice_step(*out.seasons, out.t_days);
        freeze_sea(out.planet, out.seasons, out.ice_step);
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
