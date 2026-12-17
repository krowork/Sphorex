// The deep planet's window: see deep_app.hpp.
//
//   mouse          look around (Tab frees the cursor)
//   W A S D        move; Space and C up and down; Shift faster
//   wheel          speed
//   G              walk (on the ground, with gravity) or fly
//   O              to orbit, to see the whole planet, and back: there the
//                  mouse (or W A S D) turns it, the wheel goes nearer or
//                  farther
//   left click     dig a ball of a metre and a half
//   right click    put rock; middle click: water
//   T / Y          the time later / earlier, an hour a second (else it goes
//                  on as the clock's)
//   F5             save the edits (also on leaving)
//   F12            screenshot
#include "deep_app.hpp"

#include "assets.hpp"
#include "calendar.hpp"
#include "deep_clouds.hpp"
#include "deep_controls.hpp"
#include "deep_renderer.hpp"
#include "deep_world.hpp"
#include "gl_calls.hpp"
#include "screenshot.hpp"
#include "view_settings.hpp"

#include <raylib.h>
#include <sphorex/procgen.hpp>
#include <sphorex/view.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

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
/// The level of detail of the ground that tells land from sea for the heaps.
constexpr int kLandLevel = 10;
/// The light under the clouds eases to what they let through in about this (s).
constexpr double kSunlightEaseS = 0.6;
/// How far around the eye the clouds make the sky grey (m).
constexpr double kOvercastM = 15'000.0;
/// Nothing falls on the eye with something this near over it (m).
constexpr double kRoofM = 40.0;
/// In orbit, the eye stays this many times deep.sky_m over the sea at least:
/// over the air and the clouds.
constexpr double kOrbitOverSky = 2.0;

constexpr auto kAir = static_cast<std::uint8_t>(terrain::DeepMaterial::Air);
constexpr auto kRock = static_cast<std::uint8_t>(terrain::DeepMaterial::Rock);
constexpr auto kWater = static_cast<std::uint8_t>(terrain::DeepMaterial::Water);

/// -1, 0 or 1, as one key, the other or neither (or both) is down.
double axis(int plus, int minus) { return (IsKeyDown(plus) ? 1.0 : 0.0) - (IsKeyDown(minus) ? 1.0 : 0.0); }

/// What the keys and the mouse ask of the eye in this frame (the mouse
/// looks only while it holds the cursor).
DeepInput read_input(bool cursor_free) {
    DeepInput input;
    input.forward = axis(KEY_W, KEY_S);
    input.right = axis(KEY_D, KEY_A);
    input.up = axis(KEY_SPACE, KEY_C);
    input.fast = IsKeyDown(KEY_LEFT_SHIFT);
    input.jump = IsKeyPressed(KEY_SPACE);
    input.switch_walking = IsKeyPressed(KEY_G);
    if (!cursor_free) {
        const Vector2 d = GetMouseDelta();
        input.look_x = d.x;
        input.look_y = d.y;
    }
    input.wheel = GetMouseWheelMove();
    return input;
}

/// What a deep planet is made from: the terrain of --planet, with its sea,
/// the detail and caves of deep.terrain.* and deep.caves.*, its climate and
/// (unless deep.rivers_m3s is off) its rivers and lakes, of deep.rivers.* and
/// deep.waters.*, its star and its clouds.
struct DeepPlanet {
    terrain::DeepTerrainParams params;
    std::shared_ptr<const procgen::DeepClimate> climate;
    std::shared_ptr<const terrain::DeepWaters> waters;
    std::shared_ptr<const star::StarSystem> star;
    std::shared_ptr<const clouds::CloudField> clouds;
    std::uint64_t seed = 0;
};

/// Builds it, telling how long it took, from the cache of the waters if
/// they are there.
DeepPlanet make_planet(const Options& options, const DeepWorldOptions& world_options) {
    const procgen::PlanetConfig config = planet_config(options.settings);
    const double building = GetTime();
    const procgen::PlanetModels models = procgen::build_planet_models(config);
    const terrain::VoxelPlanet& planet = *models.climate_planet;
    DeepPlanet out;
    out.climate = std::make_shared<const procgen::DeepClimate>(models);
    out.star = models.star_system;
    out.clouds = models.clouds;
    out.seed = config.tectonics.seed;
    std::printf("deep planet: built in %.1f s; the sea at %.0f m on the plates' relief, over %.0f%% of the "
                "surface\n",
                GetTime() - building, planet.sea_level_km() * 1000.0, 100.0 * planet.ocean_fraction());
    const DeepParams& deep = options.deep_params;
    out.params = terrain::deep_terrain_params(config.tectonics, planet);
    deep.apply_to(out.params);
    if (deep.rivers_m3s >= 0.0 && models.rivers) {
        const double started = GetTime();
        const terrain::DeepTerrain plain(DeepBall({.radius = out.params.tectonics.planet_radius_km * 1000.0 + 1.0,
                                                   .depth = world_options.depth}),
                                         out.params);
        const std::filesystem::path cache = deep_cache_folder(deep.cache);
        procgen::DeepWatersSource source{};
        out.waters = procgen::deep_waters(models, plain, deep.river_params(), cache, &source);
        const char* how = source == procgen::DeepWatersSource::Cache ? "read from the cache"
                          : source == procgen::DeepWatersSource::LaidAndCached ? "laid out and cached"
                                                                               : "laid out";
        std::printf("deep planet: %zu stretches of rivers of %g m3/s or more and %zu lakes, %s in %.1f s\n",
                    out.waters->rivers().size(), deep.rivers_m3s, out.waters->lakes().size(), how,
                    GetTime() - started);
    }
    return out;
}

/// Where the eye starts: at --stand (or a default place), over the ground by
/// deep.height_m, looking along --look (or at the horizon).
DeepCamera start_camera(const DeepWorld& world, const Options& options) {
    const double lat = options.stand_deg ? (*options.stand_deg)[0] : 20.0;
    const double lon = options.stand_deg ? (*options.stand_deg)[1] : 10.0;
    DeepCamera camera = world.stand(lat, lon, options.deep_params.height_m);
    if (options.look_deg) {
        camera.heading = (*options.look_deg)[0] * std::numbers::pi / 180.0;
        camera.pitch = (*options.look_deg)[1] * std::numbers::pi / 180.0;
    }
    return camera;
}

/// Digs, or puts rock or water, where the mouse's buttons ask, at what the
/// eye looks at within reach.
void edit(DeepWorld& world, const DeepCamera& camera) {
    const bool dig = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const bool rock = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    const bool water = IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE);
    if (!dig && !rock && !water) return;
    if (const auto hit = world.cast(camera.eye, camera.frame().ahead, kReach)) {
        if (dig) world.fill(hit->point, kDigRadius, kAir);
        if (rock) world.fill(hit->before, kRockRadius, kRock);
        if (water) world.fill(hit->before, kWaterRadius, kWater);
    }
}

/// How the clouds light the frame: the sun they let through to the eye
/// (eased from `sunlight`, the last frame's, over the time `dt`), how grey
/// the sky is, the cloud the eye is in and what falls around it.
DeepLight weather_light(const DeepWorld& world, const DeepClouds* sky, const DeepCamera& camera, const Vec3& sun,
                        double& sunlight, double dt) {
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
    if (is_falling(here) && !world.cast(camera.eye, camera.eye.normalized(), kRoofM)) {
        const WeatherPoint p = sky->weather_at(camera.eye);
        light.falling = falling_streaks(camera.eye, here, p.rain_mm_day, p.wind, GetTime());
        light.falling_contents = here;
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

/// The text over the picture: the frame's numbers, the date, the climate and
/// the cell under the feet, the weather, and a cross where the mouse digs.
void draw_hud(DeepWorld& world, const DeepRenderer& renderer, const DeepCamera& camera, const DeepWalker& walker,
              const DeepOrbit* orbit, const procgen::DeepClimate& climate, const star::StarSystem& star,
              double t_days, const DeepClouds* sky) {
    const std::string date = format_calendar(calendar_date(star, t_days, camera.eye));
    char moving[96];
    if (orbit != nullptr) {
        std::snprintf(moving, sizeof moving, "in orbit, %.0f km over the sea", orbit->height() / 1000.0);
    } else {
        std::snprintf(moving, sizeof moving, "%.1f m over the ground   %s %.1f m/s",
                      world.height_over_ground(camera.eye), walker.walking() ? "walking" : "flying", walker.speed());
    }
    char text[640];
    std::snprintf(text, sizeof text,
                  "%d fps   %s   %s\n"
                  "%zu chunks drawn of %zu picked   %zu waiting   %zu generating   "
                  "%.1f M triangles   GPU %.0f MiB   held %.0f MiB   edits %zu",
                  GetFPS(), moving, date.c_str(),
                  world.drawn().size(), world.picked().size(), renderer.waiting(), world.store().pending(),
                  static_cast<double>(renderer.triangles_drawn()) / 1e6,
                  static_cast<double>(renderer.bytes()) / 1048576.0,
                  static_cast<double>(world.store().held_bytes()) / 1048576.0, world.edits().edit_count());
    DrawText(text, 12, 10, 18, RAYWHITE);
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
    DrawText(text, 12, 58, 18, RAYWHITE);
    if (sky != nullptr && sky->map()) DrawText(weather_text(*sky, renderer, camera.eye).c_str(), 12, 82, 18, RAYWHITE);
    if (orbit == nullptr) DrawText("+", GetScreenWidth() / 2 - 5, GetScreenHeight() / 2 - 9, 20, RAYWHITE);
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

}  // namespace

int run_deep(const Options& options) {
    const bool benchmark = options.benchmark_frames > 0;
    // Timed, the frames do not wait for the screen (nor for a compositor that
    // holds them while the window is hidden).
    const bool timed = benchmark || options.deep_turns > 0;
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | (timed ? 0 : FLAG_VSYNC_HINT));
    InitWindow(kWindowWidth, kWindowHeight, "Sphorex Viewer — deep planet");
    std::printf("GPU: %s\n", gpu_name());
    SetExitKey(KEY_NULL);
    if (!timed) SetTargetFPS(std::max(60, GetMonitorRefreshRate(GetCurrentMonitor())));

    int status = 0;
    try {
        DeepWorldOptions world_options;
        world_options.depth = options.deep_params.depth;
        world_options.sky_m = options.deep_params.sky_m;
        world_options.pixels = options.deep_params.pixels;
        world_options.edits = options.deep_params.edits;
        world_options.pick_in_background = true;
        const DeepPlanet planet = make_planet(options, world_options);
        DeepWorld world(planet.params, world_options, std::make_shared<const procgen::BiomeSurface>(planet.climate),
                        planet.waters);
        DeepRenderer renderer(options.deep_params.view);
        if (!renderer.load_stars(asset_path(kStarMap).c_str())) std::fprintf(stderr, "no star map: %s\n", kStarMap);
        std::unique_ptr<DeepClouds> sky;
        if (options.display.clouds && planet.clouds) {
            // Over land the heaps follow the day: the ground the star warms makes them.
            const terrain::DeepTerrain& terrain = world.terrain();
            Daylight daylight{.star = [star = planet.star](double t) { return star->star_direction(t); },
                              .day_days = planet.star->solar_day_hours() / 24.0,
                              .land = [&terrain](const Vec3& dir) { return terrain.elevation(dir, kLandLevel) > 0.0; }};
            sky = std::make_unique<DeepClouds>(planet.clouds, planet.seed, world.ball(), world.terrain().sea_radius(),
                                               DeepCloudsOptions{.pixels = options.deep_params.cloud_pixels,
                                                                 .falling = options.display.rain,
                                                                 .heaps = options.deep_params.heaps,
                                                                 .daylight = daylight});
        }

        DeepCamera camera = start_camera(world, options);
        // The time runs as the clock's, but for pictures and timings.
        const bool still = timed || !options.screenshot.empty();
        double t_days = options.time_set ? options.time_days
                                         : time_at_hour(*planet.star, options.time_days, camera.eye, kStartHour);
        double sunlight = 1.0;
        DeepWalker walker;
        // In orbit (O), with the eye it left to go back to.
        std::optional<DeepOrbit> orbit;
        DeepCamera left_eye = camera;
        const double least_orbit_m = kOrbitOverSky * world_options.sky_m;
        if (options.deep_orbit) {
            orbit.emplace();
            orbit->start(camera, world.terrain().sea_radius(), least_orbit_m, true);
            orbit->step(camera, DeepInput{}, 0.0);
        }
        bool cursor_free = !options.screenshot.empty() || benchmark || options.deep_turns > 0;
        if (!cursor_free) DisableCursor();
        int frame = 0;
        double total_ms = 0.0;
        const double benchmark_started = GetTime();
        TurnTimer turns(options.deep_turns);

        while (!WindowShouldClose()) {
            const double dt = std::min(0.1, static_cast<double>(GetFrameTime()));
            if (IsKeyPressed(KEY_TAB)) {
                cursor_free = !cursor_free;
                if (cursor_free) EnableCursor(); else DisableCursor();
            }
            if (!still) t_days += dt / 86400.0;
            if (IsKeyDown(KEY_T)) t_days += dt / 24.0;
            if (IsKeyDown(KEY_Y)) t_days -= dt / 24.0;
            if (IsKeyPressed(KEY_O)) {
                if (orbit) {
                    orbit.reset();
                    camera = left_eye;
                } else {
                    left_eye = camera;
                    orbit.emplace();
                    orbit->start(camera, world.terrain().sea_radius(), least_orbit_m);
                }
            }
            if (orbit) {
                orbit->step(camera, read_input(cursor_free), dt);
            } else {
                walker.step(world, camera, read_input(cursor_free), dt);
                if (!cursor_free) edit(world, camera);
            }
            if (IsKeyPressed(KEY_F5)) world.save();

            const double started = GetTime();
            world.update(camera, static_cast<double>(GetScreenWidth()) / std::max(1, GetScreenHeight()),
                         GetRenderHeight(), [&](const ChunkKey& key) { return renderer.holds(key); });
            renderer.sync(world);
            if (sky) {
                sky->update(camera.eye, pixels_per_radian(camera.fovy, GetRenderHeight()), t_days, t_days);
                if (auto made = sky->take()) {
                    if (made->number == 1) {
                        std::size_t triangles = 0;
                        for (const auto& mesh : made->meshes) triangles += mesh->triangle_count();
                        std::printf("deep planet: the first sky, %zu chunks, %zu with clouds, %.2f M triangles, "
                                    "made in %.2f s\n",
                                    made->chunks, made->meshes.size(), static_cast<double>(triangles) / 1e6,
                                    made->seconds);
                    }
                    renderer.set_sky(std::move(made->meshes));
                }
            }
            DeepLight light = weather_light(world, sky.get(), camera, planet.star->star_direction(t_days), sunlight, dt);
            light.sun_angle = planet.star->star_angular_radius(t_days);
            const star::StarSystem::BodyAxes axes = planet.star->body_axes(t_days);
            light.star_axes = {axes.x, axes.y, axes.z};

            BeginDrawing();
            ClearBackground(BLACK);
            renderer.draw(world, camera, light, world.in_water(camera.eye));
            total_ms += 1000.0 * (GetTime() - started);
            if (options.ui) {
                draw_hud(world, renderer, camera, walker, orbit ? &*orbit : nullptr, *planet.climate, *planet.star,
                         t_days, sky.get());
            }
            EndDrawing();
            ++frame;
            if (IsKeyPressed(KEY_F12)) (void)save_screenshot("sphorex_deep.png");

            const bool all_in = settled(world, renderer) &&
                                (!sky || (sky->map() && !sky->making() && renderer.sky_waiting() == 0));
            if (options.deep_turns > 0 && turns.after_frame(world, renderer, camera, all_in)) break;
            if (!options.screenshot.empty() && (all_in || frame > 3000) && frame > 2) {
                if (!save_screenshot(options.screenshot)) status = 1;
                break;
            }
            if (benchmark && frame >= options.benchmark_frames) {
                std::printf("%d frames, %.2f ms of work each, %.2f ms in all with the GPU's; %zu chunks, %.1f M triangles\n",
                            frame, total_ms / frame, 1000.0 * (GetTime() - benchmark_started) / frame, world.drawn().size(),
                            static_cast<double>(renderer.triangles_drawn()) / 1e6);
                break;
            }
        }
        world.save();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "sphorex_viewer: %s\n", e.what());
        status = 1;
    }
    CloseWindow();
    return status;
}

}  // namespace sphorex::viewer
