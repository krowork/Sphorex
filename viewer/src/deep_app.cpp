// The viewer's window: see deep_app.hpp.
//
//   mouse          look around
//   Esc            show the controls, with the cursor free to click them
//                  (the view stops following the mouse); again, hide them
//   W A S D        move; Space and C up and down; Shift faster
//   wheel          speed
//   PgUp / PgDn    zoom in and out, as binoculars do (up to 60 times; the
//                  mouse turns as many times less)
//   G              walk (on the ground, with gravity; so it starts) or fly
//   O              to orbit, to see the whole planet, and back: there the
//                  cursor is free, the mouse dragged with its left button
//                  (or W A S D) turns the planet, a click flies down to
//                  where it was, to stand there on the surface, and the
//                  wheel goes nearer or farther
//   left click     dig a ball of a metre and a half
//   right click    put rock; middle click: water
//   N              the music of the season under the eye on or off
//   T / Y          the time later / earlier, an hour a second (else it goes
//                  on as the clock's)
//   F5             save the edits (also on leaving)
//   F12            screenshot
//
// The controls are on the screen only after Esc. The switch in the top left
// corner goes to orbit and back, as O does; a slider under it sets the zoom:
// in orbit, the height over the sea, and on the surface, the binoculars'.
// The icon in the top right corner opens a panel (deep_panel.hpp) with the
// time's speed, the music, the water and the air, which change at once, and
// the detail and the terrain, which its Apply button makes again (a new
// world, on another terrain); its Save button saves them all, with every
// planet parameter, to planet.params, and the edits. The icon beside it
// leaves, saving the edits.
#include "deep_app.hpp"

#include "assets.hpp"
#include "background.hpp"
#include "calendar.hpp"
#include "deep_clouds.hpp"
#include "deep_controls.hpp"
#include "deep_panel.hpp"
#include "deep_renderer.hpp"
#include "deep_world.hpp"
#include "frame_pace.hpp"
#include "gl_calls.hpp"
#include "music.hpp"
#include "parameter_file.hpp"
#include "screenshot.hpp"
#include "ui.hpp"

#include <raylib.h>
#include <sphorex/procgen.hpp>
#include <sphorex/view.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

constexpr int kWindowWidth = 1360;
constexpr int kWindowHeight = 860;
constexpr double kReach = 12.0;  // m: what the mouse reaches
/// The balls that the mouse digs, and fills with rock or water (radii, m).
constexpr double kDigRadius = 1.5;
constexpr double kRockRadius = 0.9;
constexpr double kWaterRadius = 1.2;
/// How far under the eye the cell under the feet is looked for (m).
constexpr double kFeetReach = 20.0;
/// The hour at the start, unless --time says when.
constexpr double kStartHour = 10.0;
/// How fast PageUp and PageDown zoom: the zoom grows by this share a second.
constexpr double kZoomPerSecond = 1.5;
/// The lines of text at the bottom: their spacing, and their margin (px).
constexpr int kHudLine = 23;
constexpr int kHudBottom = 8;
constexpr double kHudRefreshS = 0.2;  // how often its numbers are taken again
/// The level of detail of the ground that tells land from sea for the heaps.
constexpr int kLandLevel = 10;
/// The light under the clouds eases to what they let through in about this (s).
constexpr double kSunlightEaseS = 0.6;
/// Within a cloud, the light it takes per metre (1/m): what is a few
/// blocks away is lost in it. Near one, as much of it as there is cloud
/// around (DeepClouds::cloud_around()), eased over this time (s), so that
/// it does not jump from cell to cell.
constexpr double kHazeSigma = 1.0 / 60.0;
constexpr double kHazeEaseS = 0.4;
/// How far around the eye the clouds make the sky grey (m).
constexpr double kOvercastM = 15'000.0;
/// Nothing falls on the eye with something this near over it (m).
constexpr double kRoofM = 40.0;
/// In orbit, the eye stays this many times deep.sky_m over the sea at least:
/// over the air and the clouds.
constexpr double kOrbitOverSky = 2.0;
/// In orbit, the left button let go within this of where it was pressed
/// (px) is a click, not a drag.
constexpr float kClickPx = 4.0f;
/// Once the cursor is taken, the mouse does not look for this many frames:
/// what it moved to the middle of the window is not a look.
constexpr int kLookSkipFrames = 2;
/// Where the panel's button saves the parameters.
constexpr const char* kParamsFile = "planet.params";
/// Vivaldi's Four Seasons, one folder or file for each (see music.hpp).
constexpr const char* kMusic = "music";

constexpr auto kAir = static_cast<std::uint8_t>(terrain::DeepMaterial::Air);
constexpr auto kRock = static_cast<std::uint8_t>(terrain::DeepMaterial::Rock);
constexpr auto kWater = static_cast<std::uint8_t>(terrain::DeepMaterial::Water);

/// -1, 0 or 1, as one key, the other or neither (or both) is down.
double axis(int plus, int minus) { return (IsKeyDown(plus) ? 1.0 : 0.0) - (IsKeyDown(minus) ? 1.0 : 0.0); }

/// What the keys and the mouse ask of the eye in this frame (the mouse
/// looks only while it holds the cursor).
/// Zoomed in (`zoom` times), the mouse turns as many times less, as through
/// binoculars.
DeepInput read_input(bool cursor_free, bool panel_has_mouse, double zoom) {
    DeepInput input;
    input.forward = axis(KEY_W, KEY_S);
    input.right = axis(KEY_D, KEY_A);
    input.up = axis(KEY_SPACE, KEY_C);
    input.fast = IsKeyDown(KEY_LEFT_SHIFT);
    input.jump = IsKeyPressed(KEY_SPACE);
    input.switch_walking = IsKeyPressed(KEY_G);
    if (!cursor_free) {
        const Vector2 d = GetMouseDelta();
        input.look_x = d.x / zoom;
        input.look_y = d.y / zoom;
    }
    if (!panel_has_mouse) input.wheel = GetMouseWheelMove();
    return input;
}

/// What a deep planet takes from the procedural planet, and its own
/// parameters leave as they are: its models, climate, star and clouds.
struct PlanetBase {
    procgen::PlanetConfig config;
    procgen::PlanetModels models;
    std::shared_ptr<const procgen::DeepClimate> climate;
    std::shared_ptr<const star::StarSystem> star;
    std::shared_ptr<const clouds::CloudField> clouds;
    std::uint64_t seed = 0;
};

/// What a DeepClimate takes to make, in the unit of planet_models_cost().
constexpr double kDeepClimateCost = 300.0;
/// What a DeepWorld takes to make, and the eye to find where it starts.
constexpr double kWorldCost = 300.0;
/// What the first chunks a DeepWorld picks take, the first time it looks
/// at the ground's ranges.
constexpr double kFirstPicksCost = 7'500.0;

/// The window the first chunks are picked for: its width over its height,
/// and its height in pixels.
struct WindowShape {
    double aspect = 1.0;
    double pixels_high = 1.0;
};

/// The window's, as it is now.
WindowShape window_shape() {
    return {static_cast<double>(GetScreenWidth()) / std::max(1, GetScreenHeight()),
            static_cast<double>(GetRenderHeight())};
}

/// What make_base() takes, in the unit of planet_models_cost().
double base_cost(const Options& options) { return procgen::planet_models_cost(options.planet) + kDeepClimateCost; }

/// Builds it, telling how long it took, and reporting into `progress`.
PlanetBase make_base(const Options& options, ProgressSpan progress) {
    PlanetBase out;
    out.config = options.planet;
    const double building = GetTime();
    const double models_cost = procgen::planet_models_cost(out.config);
    ProgressStages stages(progress, models_cost + kDeepClimateCost);
    out.models = procgen::build_planet_models(out.config, 0.0, nullptr, stages.next(nullptr, models_cost));
    const terrain::VoxelPlanet& planet = *out.models.climate_planet;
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

/// The ground that a deep planet's own parameters make on it: its terrain,
/// with the detail and caves of deep.terrain.* and deep.caves.*, and (unless
/// deep.rivers_m3s is off) its rivers and lakes, of deep.rivers.* and
/// deep.waters.*.
struct DeepGround {
    terrain::DeepTerrainParams params;
    std::shared_ptr<const terrain::DeepWaters> waters;
};

/// What make_ground() takes, in the unit of planet_models_cost(), if it lays
/// out the waters (read from the cache, they take far less).
double ground_cost(const procgen::PlanetConfig& config, const DeepParams& deep) {
    return deep.rivers_m3s >= 0.0 ? procgen::deep_waters_cost(config, deep.river_params()) : 0.0;
}

/// Makes it, its waters from the cache if they are there, reporting into
/// `progress`.
DeepGround make_ground(const PlanetBase& base, const DeepParams& deep, ProgressSpan progress) {
    DeepGround out;
    progress.stage("deep ground");
    out.params = terrain::deep_terrain_params(base.config.tectonics, *base.models.climate_planet);
    deep.apply_to(out.params);
    if (deep.rivers_m3s >= 0.0 && base.models.rivers) {
        const double started = GetTime();
        const terrain::DeepTerrain plain(
            DeepBall({.radius = out.params.tectonics.planet_radius_km * 1000.0 + 1.0, .depth = deep.depth}),
            out.params);
        const std::filesystem::path cache = deep_cache_folder(deep.cache);
        procgen::DeepWatersSource source{};
        out.waters = procgen::deep_waters(base.models, plain, deep.river_params(), cache, &source, progress);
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

/// The world on that ground. Throws if deep.edits holds the edits of
/// another ground.
std::unique_ptr<DeepWorld> make_world(const PlanetBase& base, const DeepGround& ground, const DeepParams& deep) {
    DeepWorldOptions options;
    options.depth = deep.depth;
    options.sky_m = deep.sky_m;
    options.pixels = deep.pixels;
    options.edits = deep.edits;
    options.pick_in_background = true;
    return std::make_unique<DeepWorld>(ground.params, options,
                                       std::make_shared<const procgen::BiomeSurface>(base.climate), ground.waters);
}

/// The clouds over the world, unless they are hidden or the planet has none.
/// They hold the world's terrain: they go before it.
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
                                                          .falling = options.rain,
                                                          .heaps = deep.heaps,
                                                          .daylight = daylight});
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

/// Whether the viewer makes pictures or timings, which stand still.
bool still_of(const Options& options) {
    return options.benchmark_frames > 0 || options.deep_turns > 0 || !options.screenshot.empty();
}

/// All that the window shows, made before it opens on it (see load()).
struct Loaded {
    PlanetBase base;
    DeepGround ground;
    std::unique_ptr<DeepWorld> world;
    DeepCamera camera;
};

/// Makes the planet, its ground and world, where the eye starts and the
/// first chunks it sees in a window of that shape, for the options; reports
/// into `progress` (and throws Cancelled if it is cancelled). It takes long,
/// and runs on a thread of its own while the window shows how far it has
/// gone.
Loaded load(const Options& options, WindowShape window, ProgressSpan progress) {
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
    (void)stages.next("chunks in view", kFirstPicksCost);
    out.world->update(out.camera, window.aspect, window.pixels_high);
    progress.report(1.0);
    return out;
}

/// The ground made again by the panel's Apply, and the world on it.
struct NewGround {
    DeepGround ground;
    std::unique_ptr<DeepWorld> world;
};

/// The progress of a long computation in a box at the top of the window,
/// in the middle.
void draw_progress(const char* title, const Progress& progress) {
    const int w = std::min(520, GetScreenWidth() - 2 * kMargin);
    const char* stage = progress.stage();
    (void)draw_progress_box(title, stage[0] != '\0' ? stage : "starting", progress.fraction(),
                            (GetScreenWidth() - w) / 2, kMargin, w);
}

/// While load() works: the window, black, with how far it has gone in the
/// middle.
void draw_loading(const Progress& progress) {
    BeginDrawing();
    ClearBackground(BLACK);
    const int w = std::min(520, GetScreenWidth() - 2 * kMargin);
    const char* stage = progress.stage();
    (void)draw_progress_box("Making the planet", stage[0] != '\0' ? stage : "starting", progress.fraction(),
                            (GetScreenWidth() - w) / 2, GetScreenHeight() / 2 - 40, w);
    EndDrawing();
}

/// Digs, or puts rock or water, where the mouse's buttons ask, at what the
/// eye looks at within reach. True if it did.
bool edit(DeepWorld& world, const DeepCamera& camera) {
    const bool dig = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const bool rock = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    const bool water = IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE);
    if (!dig && !rock && !water) return false;
    const auto hit = world.cast(camera.eye, camera.frame().ahead, kReach);
    if (!hit) return false;
    if (dig) world.fill(hit->point, kDigRadius, kAir);
    if (rock) world.fill(hit->before, kRockRadius, kRock);
    if (water) world.fill(hit->before, kWaterRadius, kWater);
    return true;
}

/// Whether something stands over the eye within kRoofM, which keeps off it
/// what falls. A ray that long through the cells takes about a millisecond:
/// it is cast again only once the eye is in another cell, or the cells
/// changed (forget()).
class RoofOver {
public:
    [[nodiscard]] bool over(const DeepWorld& world, const Vec3& eye) {
        const std::optional<DeepCellId> cell = world.ball().locate(eye);
        if (!known_ || cell != cell_) {
            roofed_ = world.cast(eye, eye.normalized(), kRoofM).has_value();
            cell_ = cell;
            known_ = true;
        }
        return roofed_;
    }
    void forget() noexcept { known_ = false; }

private:
    bool known_ = false;
    std::optional<DeepCellId> cell_;
    bool roofed_ = false;
};

/// How the clouds light the frame: the sun they let through to the eye
/// (eased from `sunlight`, the last frame's, over the time `dt`), how grey
/// the sky is, the haze of the cloud the eye is in or near (eased so from
/// `haze`) and what falls around it (unless `roof` stands over the eye).
DeepLight weather_light(const DeepWorld& world, const DeepClouds* sky, const DeepCamera& camera, const Vec3& sun,
                        RoofOver& roof, double& sunlight, double& haze, double dt) {
    DeepLight light;
    light.sun = sun;
    if (sky == nullptr || !sky->map()) return light;
    const double target = sky->sunlight(camera.eye, sun);
    sunlight += (target - sunlight) * (1.0 - std::exp(-dt / kSunlightEaseS));
    light.sunlight = sunlight;
    const auto [low, high] = sky->map()->mean_cover(camera.eye, kOvercastM);
    light.overcast = std::clamp(low + 0.3 * high, 0.0, 1.0);
    // What falls around the eye, unless something is over it.
    const SkyColumn column = sky->column_at(camera.eye);
    const std::uint8_t here = column.at(camera.eye.length() - world.terrain().sea_radius());
    if (is_falling(here) && !roof.over(world, camera.eye)) {
        const WeatherPoint p = sky->weather_at(camera.eye);
        light.falling = falling_streaks(camera.eye, here, p.rain_mm_day, p.wind, GetTime());
        light.falling_contents = here;
    }
    // The cloud the eye is in or near, as its blocks are drawn: grey, lit as
    // the day is.
    haze += (sky->cloud_around(camera.eye) - haze) * (1.0 - std::exp(-dt / kHazeEaseS));
    if (haze > 1e-3) {
        const double day = std::clamp((dot(camera.eye.normalized(), sun) + 0.1) / 0.25, 0.0, 1.0);
        const double grey = 0.08 + 0.72 * day;
        light.haze_sigma = kHazeSigma * haze;
        light.haze_color = Vec3{grey, grey, grey * 1.03};
    }
    return light;
}

/// The weather over the eye, on a line.
std::string weather_text(const DeepClouds& sky, const DeepRenderer& renderer, const Vec3& eye) {
    const WeatherPoint p = sky.weather_at(eye);
    const SkyColumn column = sky.column_at(eye);
    std::string text;
    char part[160];
    if (p.genus != clouds::CloudGenus::None && p.cover > 0.0) {
        std::snprintf(part, sizeof part, "%s over %.0f%% of the sky, %.0f to %.0f m", clouds::to_string(p.genus),
                      100.0 * p.cover, p.base_m, p.top_m);
        text += part;
    } else {
        text += "clear sky";
    }
    if (p.high_genus != clouds::CloudGenus::None && p.high_cover > 0.0) {
        std::snprintf(part, sizeof part, ", %s over %.0f%%", clouds::to_string(p.high_genus), 100.0 * p.high_cover);
        text += part;
    }
    for (std::size_t i = 0; i < column.count; ++i) {
        if (is_falling(column.runs[i].contents)) {
            std::snprintf(part, sizeof part, "   %s, %.0f mm a day",
                          column.runs[i].contents == static_cast<std::uint8_t>(SkyContents::Snow) ? "snowing" : "raining",
                          p.rain_mm_day);
            text += part;
        }
    }
    std::snprintf(part, sizeof part, "   clouds %.2f M triangles%s", static_cast<double>(renderer.sky_triangles()) / 1e6,
                  sky.making() || renderer.sky_waiting() > 0 ? ", changing" : "");
    text += part;
    return text;
}

/// A number through a printf format.
std::string text_of(const char* format, double v) {
    char b[64];
    std::snprintf(b, sizeof b, format, v);
    return b;
}

/// The text over the picture, in lines from the top: the frame's numbers,
/// the date, the climate and the cell under the feet, the weather.
std::vector<std::string> hud_lines(DeepWorld& world, const DeepRenderer& renderer, const DeepCamera& camera,
                                   const DeepWalker& walker, const DeepOrbit* orbit,
                                   const procgen::DeepClimate& climate, const star::StarSystem& star, double t_days,
                                   const DeepClouds* sky) {
    const std::string date = format_calendar(calendar_date(star, t_days, camera.eye));
    char moving[96];
    if (orbit != nullptr) {
        std::snprintf(moving, sizeof moving, "in orbit, %.0f km over the sea", orbit->height() / 1000.0);
    } else {
        std::snprintf(moving, sizeof moving, "%.1f m over the ground   %s %.1f m/s%s",
                      world.height_over_ground(camera.eye), walker.walking() ? "walking" : "flying", walker.speed(),
                      camera.zoom() > 1.001 ? text_of("   zoom x%.1f", camera.zoom()).c_str() : "");
    }
    std::vector<std::string> lines;
    char text[640];
    std::snprintf(text, sizeof text, "%d fps   %s   %s", GetFPS(), moving, date.c_str());
    lines.emplace_back(text);
    std::snprintf(text, sizeof text,
                  "%zu chunks drawn of %zu picked   %zu waiting   %zu generating   "
                  "%.1f M triangles   GPU %.0f MiB   held %.0f MiB   edits %zu",
                  world.drawn().size(), world.picked().size(), renderer.waiting(), world.store().pending(),
                  static_cast<double>(renderer.triangles_drawn()) / 1e6,
                  static_cast<double>(renderer.bytes()) / 1048576.0,
                  static_cast<double>(world.store().held_bytes()) / 1048576.0, world.edits().edit_count());
    lines.emplace_back(text);
    // The climate of the ground under the eye.
    const Vec3 down = camera.eye.normalized();
    const double ground = world.terrain().elevation(down, 0);
    if (ground >= 0.0) {
        const surface::BiomeClimate here = climate.climate_at(down, ground);
        // The cell under the feet.
        const auto hit = world.cast(camera.eye, -down, kFeetReach);
        const char* under = hit ? terrain::to_string(static_cast<terrain::DeepMaterial>(
                                      world.edits().contents(world.ball().cell_of(hit->cell))))
                                : "-";
        std::snprintf(text, sizeof text,
                      "%s, %s   ground %.0f m   %.1f C mean, %.1f C in summer   %.1f mm of rain a day%s",
                      surface::to_string(surface::classify_biome(here)), under, ground, here.mean_c, here.warmest_c,
                      here.precipitation_mm_day, here.ice_sheet ? "   ice sheet" : "");
    } else {
        std::snprintf(text, sizeof text, "sea   %.0f m deep", -ground);
    }
    lines.emplace_back(text);
    if (sky != nullptr && sky->map()) lines.push_back(weather_text(*sky, renderer, camera.eye));
    return lines;
}

/// The lines of hud_lines() at the bottom left, and a cross where the mouse
/// digs.
void draw_hud(const std::vector<std::string>& lines, bool orbit) {
    int y = GetScreenHeight() - kHudBottom - static_cast<int>(lines.size()) * kHudLine;
    for (const std::string& line : lines) {
        DrawText(line.c_str(), 12, y, 18, RAYWHITE);
        y += kHudLine;
    }
    if (!orbit) DrawText("+", GetScreenWidth() / 2 - 5, GetScreenHeight() / 2 - 9, 20, RAYWHITE);
}

/// Writes every parameter, the planet's and the deep planet's as the panel
/// has them, and the edits; tells how it went.
std::string save_all(const Options& options, const DeepParams& deep, DeepWorld& world) {
    world.save();
    std::ofstream file(kParamsFile);
    save_parameters(options.planet, deep, file);
    file.flush();
    char text[160];
    if (!file) {
        std::snprintf(text, sizeof text, "could not write %s", kParamsFile);
    } else if (options.deep_params.edits.empty()) {
        std::snprintf(text, sizeof text, "saved %s; edits are kept only with deep.edits", kParamsFile);
    } else {
        std::snprintf(text, sizeof text, "saved %s and %zu edits", kParamsFile, world.edits().edit_count());
    }
    std::printf("deep planet: %s\n", text);
    return text;
}

/// Has all that is picked been made and sent to the GPU, and drawn?
bool settled(DeepWorld& world, const DeepRenderer& renderer) {
    return !world.picking() && world.store().pending() == 0 && renderer.waiting() == 0 &&
           world.drawn().size() == world.picked().size();
}

/// --deep-turns: once all is in, turns a quarter to the right, and tells
/// how long the chunks in the window, those of its margin and all took.
class TurnTimer {
public:
    explicit TurnTimer(int turns) : turns_(turns), started_(GetTime()) {}

    /// After each frame; true once it has turned as many times as asked.
    bool after_frame(DeepWorld& world, const DeepRenderer& renderer, DeepCamera& camera, bool all_in) {
        ++frames_;
        if (!world.picking()) {
            const auto held = [&](std::size_t n) {
                for (std::size_t i = 0; i < n; ++i) {
                    if (!renderer.holds(world.picked()[i])) return false;
                }
                return true;
            };
            if (window_at_ < 0.0 && held(world.in_window())) window_at_ = GetTime() - started_;
            if (seen_at_ < 0.0 && held(world.seen())) seen_at_ = GetTime() - started_;
        }
        if (!all_in || frames_ <= 2) return false;
        const double took = GetTime() - started_;
        std::printf("%s: the window in after %.2f s, with its margin %.2f s, all %.2f s; %d frames "
                    "(%.0f a second); %zu chunks, %zu in the window, %zu seen\n",
                    done_ == 0 ? "start" : "turn", window_at_, seen_at_, took, frames_, frames_ / took,
                    world.picked().size(), world.in_window(), world.seen());
        std::fflush(stdout);
        if (done_++ == turns_) return true;
        camera.turn(std::numbers::pi / 2.0, 0.0);
        started_ = GetTime();
        frames_ = 0;
        seen_at_ = window_at_ = -1.0;
        return false;
    }

private:
    int turns_;
    int done_ = 0;  ///< turns made (the first report is the start's)
    int frames_ = 0;
    double started_;
    double seen_at_ = -1.0, window_at_ = -1.0;
};

/// Moves a camera up or down by what the ground under it rose or sank from
/// `before` (its height over the old ground) when it was made again.
void keep_height(DeepCamera& camera, const DeepWorld& world, double before) {
    const double now = world.height_over_ground(camera.eye);
    camera.eye = camera.eye + camera.eye.normalized() * (before - now);
}

/// The viewer's state while the window is open, and what each frame does
/// with it. Its members go in the order they must be made: the clouds hold
/// the world's terrain, so they go before it.
class DeepApp {
public:
    /// On what load() made.
    DeepApp(const Options& options, Loaded loaded)
        : options_(options),
          benchmark_(options.benchmark_frames > 0),
          // The time runs as the clock's, but for pictures and timings.
          still_(still_of(options)),
          base_(std::move(loaded.base)),
          ground_(std::move(loaded.ground)),
          world_(std::move(loaded.world)),
          renderer_(options.deep_params.view),
          camera_(loaded.camera),
          left_eye_(camera_),
          least_orbit_m_(kOrbitOverSky * options.deep_params.sky_m),
          always_free_(!options.screenshot.empty() || benchmark_ || options.deep_turns > 0),
          max_fps_(options.deep_params.max_fps),
          benchmark_started_(GetTime()),
          turns_(options.deep_turns),
          panel_(DeepSettings{.params = options.deep_params}) {
        if (!renderer_.load_stars(asset_path(kStarMap).c_str())) std::fprintf(stderr, "no star map: %s\n", kStarMap);
        sky_ = make_sky(base_, *world_, options, options.deep_params);
        camera_.set_zoom(options.surface_zoom);
        left_eye_ = camera_;
        // On foot from the start, but for pictures and timings, which stay
        // where they are put.
        walker_.set_walking(!still_);
        t_days_ = options.time_set ? options.time_days
                                   : time_at_hour(*base_.star, options.time_days, camera_.eye, kStartHour);
        if (options.deep_orbit) {
            orbit_.emplace();
            orbit_->start(camera_, world_->terrain().sea_radius(), least_orbit_m_, true);
            orbit_->step(camera_, DeepInput{}, 0.0);
            camera_.fovy = DeepCamera::kWideFovy;  // the zoom is the binoculars', on the surface
        }
        update_cursor();
        // The music of the seasons, but for pictures and timings.
        if (!still_) {
            music_.emplace(asset_path(kMusic));
            if (!music_->any()) {
                std::fprintf(stderr, "no music of the seasons in %s (viewer/assets/fetch_music.sh downloads it)\n",
                             asset_path(kMusic).c_str());
                music_.reset();
            }
        }
    }

    /// Runs until the window is closed, or a picture or a timing is done.
    /// Returns the exit status.
    int run() {
        while (!WindowShouldClose()) {
            pace_frames();
            const double dt = std::min(0.1, static_cast<double>(GetFrameTime()));
            if (!handle_controls()) break;
            advance_time(dt);
            move(dt);
            if (IsKeyPressed(KEY_F5)) world_->save();

            const double started = GetTime();
            update_scene();
            const DeepLight light = frame_light(dt);
            BeginDrawing();
            ClearBackground(BLACK);
            // Blurred far on the surface, and flying down to it.
            const bool surface = !orbit_ || orbit_->height() < orbit_->least_m();
            renderer_.draw(*world_, camera_, light, world_->in_water(camera_.eye), surface);
            total_ms_ += 1000.0 * (GetTime() - started);
            draw_overlay();
            EndDrawing();
            ++frame_;
            if (IsKeyPressed(KEY_F12)) (void)save_screenshot("sphorex_deep.png");
            if (regenerate_) {
                regenerate_ = false;
                panel_.set_status(apply_panel());
            }
            take_remade();
            if (done()) break;
        }
        world_->save();
        sky_.reset();  // before the world, whose terrain it holds
        return status_;
    }

private:
    /// Timings take all the frames they can.
    [[nodiscard]] bool timed() const { return benchmark_ || options_.deep_turns > 0; }

    /// Keeps the frames in step with the screen (frame_pace()), each shown
    /// for a whole number of its refreshes on average, as max_fps_ asks;
    /// again when it or the screen's refresh change (the window moved to
    /// another screen). raylib's timer keeps that pace, with the vsync of
    /// every refresh: a swap interval of more than one, which would keep it
    /// exactly, dropped to a frame or two a second under XWayland with the
    /// NVIDIA driver.
    void pace_frames() {
        if (timed()) return;
        const int hz = GetMonitorRefreshRate(GetCurrentMonitor());
        if (hz == paced_hz_ && max_fps_ == paced_fps_) return;
        paced_hz_ = hz;
        paced_fps_ = max_fps_;
        const FramePace pace = frame_pace(max_fps_, hz);
        SetTargetFPS(static_cast<int>(std::lround(pace.fps > 0.0 ? pace.fps : 60.0)));
        panel_.set_screen_hz(hz);
    }

    /// The cursor is free with the controls shown, in orbit, and for
    /// pictures and timings; else the view follows the mouse.
    void update_cursor() {
        const bool free = always_free_ || controls_ || orbit_.has_value();
        if (free == cursor_free_) return;
        cursor_free_ = free;
        if (cursor_free_) {
            EnableCursor();
        } else {
            DisableCursor();
            look_skip_ = kLookSkipFrames;
        }
    }

    /// Whether the mouse looks in this frame: while it holds the cursor, but
    /// for the first frames after it took it, as it moves to the middle.
    bool mouse_looks() {
        if (cursor_free_) return false;
        if (look_skip_ > 0) {
            --look_skip_;
            (void)GetMouseDelta();
            return false;
        }
        return true;
    }

    /// To orbit and back to where the eye was (O, or the switch).
    void switch_camera() {
        if (orbit_) {
            orbit_.reset();
            camera_ = left_eye_;  // with its zoom
        } else {
            left_eye_ = camera_;
            orbit_.emplace();
            // Up from the ground (or the water) under the eye.
            const terrain::DeepTerrain& terrain = world_->terrain();
            const double ground = terrain.sea_radius() + std::max(0.0, terrain.elevation(camera_.eye.normalized(), 0));
            orbit_->start(camera_, terrain.sea_radius(), least_orbit_m_, false, ground);
            camera_.fovy = DeepCamera::kWideFovy;  // the zoom is the binoculars', on the surface
        }
        pressed_ = false;
        update_cursor();
    }

    DeepCameraView camera_view() const {
        if (!orbit_) return DeepCameraView{.zoom = camera_.zoom(), .most_zoom = DeepCamera::kMostZoom};
        return DeepCameraView{.in_orbit = true,
                              .height_m = orbit_->height_asked(),
                              .least_m = orbit_->least_m(),
                              .most_m = orbit_->most_m()};
    }

    /// Esc, and the controls on the screen while they are shown. False if
    /// they asked to leave.
    bool handle_controls() {
        // Esc shows the controls and frees the cursor to click them, so the
        // view stops following the mouse; again, it hides them all.
        if (IsKeyPressed(KEY_ESCAPE)) {
            controls_ = !controls_;
            if (!controls_) {
                panel_.set_open(false);
                panel_.set_help_open(false);
            }
            update_cursor();
        }
        panel_has_mouse_ = false;
        if (!options_.ui) return true;
        PanelMouse mouse;
        if (controls_) {
            mouse = {GetMousePosition(), IsMouseButtonPressed(MOUSE_BUTTON_LEFT), IsMouseButtonDown(MOUSE_BUTTON_LEFT),
                     GetMouseWheelMove()};
        }
        const DeepCameraInput camera_asked = camera_controls_.handle(mouse, camera_view());
        if (camera_asked.switch_camera) switch_camera();
        if (camera_asked.height_m && orbit_) orbit_->set_height(*camera_asked.height_m);
        if (camera_asked.zoom && !orbit_) camera_.set_zoom(*camera_asked.zoom);
        const DeepPanelInput asked = panel_.handle(mouse, GetScreenWidth());
        panel_has_mouse_ = asked.captures || camera_asked.captures;
        if (asked.quit) return false;
        for (const DeepTarget target : asked.changed) {
            if (target == DeepTarget::View) renderer_.set_view(panel_.settings().params.view);
            if (target == DeepTarget::Frames) max_fps_ = panel_.settings().params.max_fps;
        }
        // Apply was clicked: made again after this frame, which says so.
        if (asked.apply) {
            regenerate_ = true;
            if (!remaking_) panel_.set_status("making it again...");
        }
        if (asked.save) panel_.set_status(save_all(options_, panel_.settings().params, *world_));
        return true;
    }

    /// The clock (T and Y move it by hand), and the music of its season.
    void advance_time(double dt) {
        if (!still_) t_days_ += panel_.settings().time_rate * dt / 86400.0;
        if (IsKeyDown(KEY_T)) t_days_ += dt / 24.0;
        if (IsKeyDown(KEY_Y)) t_days_ -= dt / 24.0;
        if (IsKeyPressed(KEY_N)) panel_.set_music(!panel_.settings().music);
        if (music_) {
            std::optional<Season> season;
            if (panel_.settings().music) season = calendar_date(*base_.star, t_days_, camera_.eye).season;
            music_->update(season, dt);
        }
    }

    /// The eye: to orbit and back, the zoom, and its moves; on the surface,
    /// the mouse's edits.
    void move(double dt) {
        if (IsKeyPressed(KEY_O)) switch_camera();
        if (orbit_) {
            DeepInput input = read_input(true, panel_has_mouse_, 1.0);
            orbit_mouse(input);
            orbit_->step(camera_, input, dt);
            if (orbit_->landed()) land();
            return;
        }
        // PageUp and PageDown zoom, as binoculars do, on the surface.
        double zoom = camera_.zoom();
        if (IsKeyDown(KEY_PAGE_UP)) zoom *= 1.0 + kZoomPerSecond * dt;
        if (IsKeyDown(KEY_PAGE_DOWN)) zoom /= 1.0 + kZoomPerSecond * dt;
        camera_.set_zoom(zoom);
        walker_.step(*world_, camera_, read_input(!mouse_looks(), panel_has_mouse_, camera_.zoom()), dt);
        if (!cursor_free_ && edit(*world_, camera_)) roof_.forget();
    }

    /// In orbit, the left button: dragged, it turns the planet (`input`'s
    /// look); clicked, the eye flies over where it was. Not on the controls.
    void orbit_mouse(DeepInput& input) {
        const Vector2 at = GetMousePosition();
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !panel_has_mouse_) {
            pressed_ = true;
            dragging_ = false;
            pressed_at_ = last_at_ = at;
        }
        if (!pressed_) return;
        if (!dragging_ && std::hypot(at.x - pressed_at_.x, at.y - pressed_at_.y) > kClickPx) dragging_ = true;
        if (dragging_) {
            input.look_x = at.x - last_at_.x;
            input.look_y = at.y - last_at_.y;
            last_at_ = at;
        }
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return;
        pressed_ = false;
        if (dragging_) return;
        const double w = std::max(1, GetScreenWidth()), h = std::max(1, GetScreenHeight());
        const auto place = orbit_->pick(camera_, 2.0 * at.x / w - 1.0, 1.0 - 2.0 * at.y / h, w / h);
        if (!place) return;
        // To stand on the ground there, or over the water.
        const terrain::DeepTerrain& terrain = world_->terrain();
        const double ground = terrain.sea_radius() + std::max(0.0, terrain.elevation(place->normalized(), 0));
        orbit_->fly_to(*place, ground, options_.deep_params.height_m);
    }

    /// The flight down from orbit is over: the eye is on the surface where it
    /// landed, walking on land (if it was) and flying over the sea.
    void land() {
        orbit_.reset();
        // The view follows the mouse at once: the controls, if shown, go.
        controls_ = false;
        panel_.set_open(false);
        panel_.set_help_open(false);
        camera_.fovy = DeepCamera::kWideFovy;
        walker_.set_walking(world_->terrain().elevation(camera_.eye.normalized(), 0) > 0.0);
        pressed_ = false;
        update_cursor();
    }

    /// The chunks for the eye, and the clouds around it.
    void update_scene() {
        world_->update(camera_, static_cast<double>(GetScreenWidth()) / std::max(1, GetScreenHeight()),
                       GetRenderHeight(), [&](const ChunkKey& key) { return renderer_.holds(key); });
        renderer_.sync(*world_);
        if (!sky_) return;
        // The clouds are all around the eye: their detail, as the backdrop's,
        // is that of the view without a zoom.
        sky_->update(camera_.eye, pixels_per_radian(camera_.wide_fovy(), GetRenderHeight()), t_days_, t_days_);
        if (auto made = sky_->take()) {
            if (made->number == 1) {
                std::size_t triangles = 0;
                for (const auto& mesh : made->meshes) triangles += mesh->triangle_count();
                std::printf("deep planet: the first sky, %zu chunks, %zu with clouds, %.2f M triangles, "
                            "made in %.2f s\n",
                            made->chunks, made->meshes.size(), static_cast<double>(triangles) / 1e6, made->seconds);
            }
            renderer_.set_sky(std::move(made->meshes));
        }
    }

    /// The light of the frame: the star's, through the clouds, and the moon's.
    DeepLight frame_light(double dt) {
        DeepLight light =
            weather_light(*world_, sky_.get(), camera_, base_.star->star_direction(t_days_), roof_, sunlight_, haze_, dt);
        light.sun_angle = base_.star->star_angular_radius(t_days_);
        const star::StarSystem::BodyAxes axes = base_.star->body_axes(t_days_);
        light.star_axes = {axes.x, axes.y, axes.z};
        if (const std::shared_ptr<const star::Moon>& moon = base_.models.moon) {
            const star::StarSystem::BodyAxes own = moon->axes(t_days_);
            light.moon = {.present = true,
                          .centre = moon->position_km(t_days_) * 1000.0,
                          .radius_m = moon->params().radius_km * 1000.0,
                          .axes = {own.x, own.y, own.z},
                          .albedo = moon->params().albedo,
                          .planet_radius_m = world_->terrain().sea_radius()};
            // In an eclipse of the sun, the moon hides some of it from the eye.
            light.sunlight *= moon->starlight_at(t_days_, camera_.eye / 1000.0);
        }
        return light;
    }

    /// The text over the picture, and the controls while they are shown.
    void draw_overlay() {
        if (!options_.ui) return;
        // Its numbers a few times a second: some of them lock the store, or
        // look at the terrain under the eye.
        if (const double now = GetTime(); now - hud_at_ >= kHudRefreshS) {
            hud_ = hud_lines(*world_, renderer_, camera_, walker_, orbit_ ? &*orbit_ : nullptr, *base_.climate,
                             *base_.star, t_days_, sky_.get());
            hud_at_ = now;
        }
        draw_hud(hud_, orbit_.has_value());
        if (remaking_) {
            draw_progress(remaking_->cancelled() ? "Stopping" : "Making the ground again", remaking_->progress());
        }
        if (controls_) {
            const Vector2 pointer = GetMousePosition();
            camera_controls_.draw(pointer, camera_view());
            panel_.draw(pointer, GetScreenWidth());
        }
    }

    /// Makes again what the panel's Apply asks for: only their detail, at
    /// once, if the ground is the same; else the ground, with the world on
    /// it, on a thread of its own (take_remade() takes them), while the
    /// frames go on with the old ones. Clicked again meanwhile, what is being
    /// made is stopped, and made again as the panel then has it. Tells how
    /// it went.
    std::string apply_panel() {
        if (remaking_) {
            remaking_->cancel();
            apply_again_ = true;
            return "stopping, to make it again as it is now...";
        }
        const DeepParams wanted = panel_.settings().params;
        if (wanted.same_ground(panel_.applied().params)) {
            world_->set_pixels(wanted.pixels);
            if (sky_) sky_->set_pixels(wanted.cloud_pixels);
            panel_.mark_applied();
            return "applied the detail";
        }
        world_->save();  // the new world reads the edits kept
        remade_params_ = wanted;
        remaking_started_ = GetTime();
        // Its first chunks for the eye as it is now: once in place, it picks
        // them again where the eye has gone, without waiting.
        const double ground = ground_cost(base_.config, wanted);
        remaking_ = std::make_unique<Background<NewGround>>(
            [this, wanted, ground, camera = camera_, window = window_shape()](ProgressSpan progress) {
                ProgressStages stages(progress, ground + kWorldCost + kFirstPicksCost);
                NewGround out;
                out.ground = make_ground(base_, wanted, stages.next(nullptr, ground));
                (void)stages.next("world", kWorldCost);
                out.world = make_world(base_, out.ground, wanted);
                (void)stages.next("chunks in view", kFirstPicksCost);
                out.world->update(camera, window.aspect, window.pixels_high);
                progress.report(1.0);
                return out;
            });
        return "making the ground again...";
    }

    /// Once what apply_panel() makes is done: puts it in place of the old
    /// ground and world, with the eye as high over the new ground as it was
    /// over the old, and the clouds made again over it; tells how it went.
    void take_remade() {
        if (!remaking_ || !remaking_->done()) return;
        std::unique_ptr<Background<NewGround>> done = std::move(remaking_);
        try {
            NewGround made = done->take();
            const double eye_height = world_->height_over_ground(camera_.eye);
            const double left_height = world_->height_over_ground(left_eye_.eye);
            sky_.reset();  // it holds the old terrain
            renderer_.forget_chunks();
            world_ = std::move(made.world);
            roof_.forget();
            ground_ = std::move(made.ground);
            sky_ = make_sky(base_, *world_, options_, remade_params_);
            if (!orbit_) keep_height(camera_, *world_, eye_height);
            keep_height(left_eye_, *world_, left_height);
            panel_.mark_applied(remade_params_);
            char text[200];
            std::snprintf(text, sizeof text, "made the ground again in %.1f s", GetTime() - remaking_started_);
            std::printf("deep planet: %s\n", text);
            panel_.set_status(text);
        } catch (const Cancelled&) {
            panel_.set_status("stopped");
        } catch (const std::exception& e) {
            std::fprintf(stderr, "deep planet: could not make the ground again: %s\n", e.what());
            // The edits kept are of the old ground, and refuse another.
            if (std::string_view(e.what()).starts_with("DeepEdits:")) {
                panel_.set_status("not made again: deep.edits holds edits of this ground");
            } else {
                panel_.set_status(std::string("not made again: ") + e.what());
            }
        }
        if (std::exchange(apply_again_, false)) panel_.set_status(apply_panel());
    }

    /// After each frame: has the screenshot, the timing or the turns asked
    /// for been done?
    bool done() {
        const bool all_in = settled(*world_, renderer_) &&
                            (!sky_ || (sky_->map() && !sky_->making() && !renderer_.sky_changing()));
        if (options_.deep_turns > 0 && turns_.after_frame(*world_, renderer_, camera_, all_in)) return true;
        if (!options_.screenshot.empty() && (all_in || frame_ > 3000) && frame_ > 2) {
            if (!save_screenshot(options_.screenshot)) status_ = 1;
            return true;
        }
        if (benchmark_ && frame_ >= options_.benchmark_frames) {
            std::printf("%d frames, %.2f ms of work each, %.2f ms in all with the GPU's; %zu chunks, %.1f M triangles\n",
                        frame_, total_ms_ / frame_, 1000.0 * (GetTime() - benchmark_started_) / frame_,
                        world_->drawn().size(), static_cast<double>(renderer_.triangles_drawn()) / 1e6);
            return true;
        }
        return false;
    }

    const Options& options_;
    const bool benchmark_;
    const bool still_;
    const PlanetBase base_;
    DeepGround ground_;
    std::unique_ptr<DeepWorld> world_;
    DeepRenderer renderer_;
    std::unique_ptr<DeepClouds> sky_;

    DeepCamera camera_;
    DeepCamera left_eye_;              ///< the eye that orbit left, to go back to
    std::optional<DeepOrbit> orbit_;   ///< in orbit (O)
    const double least_orbit_m_;
    DeepWalker walker_;
    double t_days_ = 0.0;
    double sunlight_ = 1.0;
    double haze_ = 0.0;  ///< how much of the cloud's haze the eye sees, eased
    RoofOver roof_;

    const bool always_free_;           ///< for pictures and timings
    bool cursor_free_ = true;          ///< as a window opens
    int look_skip_ = 0;                ///< frames the mouse does not look yet
    /// In orbit, the left button pressed (where, and where it was in the last
    /// frame), and whether it is a drag.
    bool pressed_ = false, dragging_ = false;
    Vector2 pressed_at_{}, last_at_{};
    bool controls_ = false;            ///< shown (Esc), with the cursor free
    bool panel_has_mouse_ = false;
    bool regenerate_ = false;          ///< Apply was clicked: made again after this frame

    double max_fps_;          ///< DeepParams::max_fps, as the panel has it
    int paced_hz_ = -1;       ///< the screen's refresh and max_fps_ the frames were paced by last
    double paced_fps_ = -1.0;

    int frame_ = 0;
    double total_ms_ = 0.0;
    std::vector<std::string> hud_;  ///< hud_lines(), as last taken
    double hud_at_ = -1e9;          ///< when (GetTime())
    const double benchmark_started_;
    TurnTimer turns_;
    int status_ = 0;

    DeepPanel panel_;
    DeepCameraControls camera_controls_;
    std::optional<SeasonMusic> music_;

    /// The ground that Apply makes again, while it is made (see
    /// apply_panel()), from these parameters, since then. Last: stopped
    /// before what it is made from goes.
    DeepParams remade_params_;
    double remaking_started_ = 0.0;
    bool apply_again_ = false;  ///< Apply was clicked again meanwhile
    std::unique_ptr<Background<NewGround>> remaking_;
};

}  // namespace

int run_deep(const Options& options) {
    // Timed, the frames do not wait for the screen (nor for a compositor that
    // holds them while the window is hidden).
    const bool timed = options.benchmark_frames > 0 || options.deep_turns > 0;
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | (timed ? 0 : FLAG_VSYNC_HINT));
    InitWindow(kWindowWidth, kWindowHeight, "Sphorex Viewer — deep planet");
    std::printf("GPU: %s\n", gpu_name());
    SetExitKey(KEY_NULL);

    int status = 0;
    try {
        // The planet is made on a thread of its own, while the window says
        // how far it has gone; closed meanwhile, it stops it and leaves.
        auto loading = std::make_unique<Background<Loaded>>(
            [&options, window = window_shape()](ProgressSpan progress) { return load(options, window, progress); });
        SetTargetFPS(30);
        while (!loading->done()) {
            if (WindowShouldClose()) {
                loading->cancel();
                CloseWindow();
                return 0;  // `loading` waits for its thread to stop
            }
            draw_loading(loading->progress());
        }
        SetTargetFPS(0);  // the app paces its own frames
        DeepApp app(options, loading->take());
        loading.reset();
        status = app.run();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "sphorex_viewer: %s\n", e.what());
        status = 1;
    }
    CloseWindow();
    return status;
}

}  // namespace sphorex::viewer
