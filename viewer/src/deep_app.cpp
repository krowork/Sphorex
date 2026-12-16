// The deep planet's window: see deep_app.hpp.
//
//   mouse          look around (Tab frees the cursor)
//   W A S D        move; Space and C up and down; Shift faster
//   wheel          speed
//   G              walk (on the ground, with gravity) or fly
//   left click     dig a ball of a metre and a half
//   right click    put rock; middle click: water
//   T / Y          the sun later / earlier in the day
//   F5             save the edits (also on leaving)
//   F12            screenshot
#include "deep_app.hpp"

#include "deep_renderer.hpp"
#include "deep_world.hpp"
#include "gl_calls.hpp"
#include "view_settings.hpp"

#include <raylib.h>
#include <sphorex/procgen.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <numbers>
#include <string>

namespace sphorex::viewer {

namespace {

constexpr double kEyeHeight = 1.7;
constexpr double kGravity = 9.81;
constexpr double kReach = 12.0;  // m: what the mouse reaches

bool solid(DeepWorld& world, const Vec3& point) {
    const std::optional<DeepCellId> id = world.ball().locate(point);
    if (!id) return false;
    const std::uint8_t c = world.edits().contents(world.ball().cell_of(*id));
    return c != static_cast<std::uint8_t>(terrain::DeepMaterial::Air) &&
           c != static_cast<std::uint8_t>(terrain::DeepMaterial::Water);
}

/// Moves the eye, unless where it would go (or under it, to its feet) is in
/// something solid.
void move_clear(DeepWorld& world, DeepCamera& camera, double forward, double right, double up, bool walking) {
    DeepCamera next = camera;
    next.move(forward, right, up);
    const Vec3 down = -next.eye.normalized();
    const bool blocked = solid(world, next.eye) || (walking && solid(world, next.eye + down * (kEyeHeight - 0.3)));
    if (!blocked) camera = next;
}

Vec3 sun_at(double hour, const Vec3& eye) {
    // Over the eye's meridian at noon, on the equator's plane.
    const double longitude = std::atan2(eye.y, eye.x) + (hour - 12.0) / 24.0 * 2.0 * std::numbers::pi;
    return Vec3{std::cos(longitude), std::sin(longitude), 0.25}.normalized();
}

}  // namespace

int run_deep(const Options& options) {
    const bool benchmark = options.benchmark_frames > 0;
    // Timed, the frames do not wait for the screen (nor for a compositor that
    // holds them while the window is hidden).
    const bool timed = benchmark || options.deep_turns > 0;
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | (timed ? 0 : FLAG_VSYNC_HINT));
    InitWindow(1360, 860, "Sphorex Viewer — deep planet");
    std::printf("GPU: %s\n", gpu_name());
    SetExitKey(KEY_NULL);
    if (!timed) SetTargetFPS(std::max(60, GetMonitorRefreshRate(GetCurrentMonitor())));

    try {
        DeepWorldOptions world_options;
        world_options.pixels = options.deep_pixels;
        world_options.edits = options.deep_edits;
        world_options.pick_in_background = true;
        // The planet of --planet, whose sea and climate it takes.
        const procgen::PlanetConfig config = planet_config(options.settings);
        const double building = GetTime();
        const procgen::PlanetModels models = procgen::build_planet_models(config);
        const terrain::VoxelPlanet& planet = *models.climate_planet;
        const auto climate = std::make_shared<const procgen::DeepClimate>(models);
        std::printf("deep planet: built in %.1f s; the sea at %.0f m on the plates' relief, over %.0f%% of the "
                    "surface\n",
                    GetTime() - building, planet.sea_level_km() * 1000.0, 100.0 * planet.ocean_fraction());
        const terrain::DeepTerrainParams params = terrain::deep_terrain_params(config.tectonics, planet);
        std::shared_ptr<const terrain::DeepWaters> waters;
        if (options.deep_rivers >= 0.0 && models.rivers) {
            const double started = GetTime();
            const terrain::DeepTerrain plain(DeepBall({.radius = params.tectonics.planet_radius_km * 1000.0 + 1.0,
                                                       .depth = world_options.depth}),
                                             params);
            procgen::DeepRiverParams rivers;
            rivers.min_discharge_m3s = options.deep_rivers;
            const std::filesystem::path cache = deep_cache_folder(options.deep_cache);
            procgen::DeepWatersSource source{};
            waters = procgen::deep_waters(models, plain, rivers, cache, &source);
            const char* how = source == procgen::DeepWatersSource::Cache ? "read from the cache"
                              : source == procgen::DeepWatersSource::LaidAndCached ? "laid out and cached"
                                                                                   : "laid out";
            std::printf("deep planet: %zu stretches of rivers of %g m3/s or more and %zu lakes, %s in %.1f s\n",
                        waters->rivers().size(), options.deep_rivers, waters->lakes().size(), how,
                        GetTime() - started);
        }
        DeepWorld world(params, world_options, std::make_shared<const procgen::BiomeSurface>(climate), waters);
        DeepRenderer renderer;

        const double lat = options.stand_deg ? (*options.stand_deg)[0] : 20.0;
        const double lon = options.stand_deg ? (*options.stand_deg)[1] : 10.0;
        DeepCamera camera = world.stand(lat, lon, options.deep_height);
        if (options.look_deg) {
            camera.heading = (*options.look_deg)[0] * std::numbers::pi / 180.0;
            camera.pitch = (*options.look_deg)[1] * std::numbers::pi / 180.0;
        }
        double hour = 10.0;
        double speed = 6.0;  // m/s
        bool walking = false;
        double fall = 0.0;  // m/s
        bool cursor_free = !options.screenshot.empty() || benchmark || options.deep_turns > 0;
        if (!cursor_free) DisableCursor();
        int frame = 0;
        double total_ms = 0.0;
        int turns = 0, turn_frames = 0;
        double turn_started = GetTime(), seen_at = -1.0, window_at = -1.0;

        while (!WindowShouldClose()) {
            const double dt = std::min(0.1, static_cast<double>(GetFrameTime()));
            if (IsKeyPressed(KEY_TAB)) {
                cursor_free = !cursor_free;
                if (cursor_free) EnableCursor(); else DisableCursor();
            }
            if (!cursor_free) {
                const Vector2 d = GetMouseDelta();
                camera.turn(0.0025 * d.x, -0.0025 * d.y);
            }
            speed = std::clamp(speed * std::pow(1.25, GetMouseWheelMove()), 0.5, 2e5);
            if (IsKeyPressed(KEY_G)) {
                walking = !walking;
                fall = 0.0;
            }
            if (IsKeyDown(KEY_T)) hour += dt;
            if (IsKeyDown(KEY_Y)) hour -= dt;
            const double step = speed * dt * (IsKeyDown(KEY_LEFT_SHIFT) ? 8.0 : 1.0);
            const double forward = step * ((IsKeyDown(KEY_W) ? 1.0 : 0.0) - (IsKeyDown(KEY_S) ? 1.0 : 0.0));
            const double right = step * ((IsKeyDown(KEY_D) ? 1.0 : 0.0) - (IsKeyDown(KEY_A) ? 1.0 : 0.0));
            double up = walking ? 0.0 : step * ((IsKeyDown(KEY_SPACE) ? 1.0 : 0.0) - (IsKeyDown(KEY_C) ? 1.0 : 0.0));
            if (walking) {
                const Vec3 feet = camera.eye - camera.eye.normalized() * kEyeHeight;
                if (solid(world, feet)) {
                    fall = IsKeyPressed(KEY_SPACE) ? 5.0 : 0.0;
                } else {
                    fall -= kGravity * dt;
                }
                up = fall * dt;
            }
            if (forward != 0.0 || right != 0.0) move_clear(world, camera, forward, right, 0.0, walking);
            if (up != 0.0) {
                const Vec3 before = camera.eye;
                move_clear(world, camera, 0.0, 0.0, up, false);
                if (camera.eye == before) fall = 0.0;
            }

            // Digging and building.
            const bool dig = IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !cursor_free;
            const bool rock = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !cursor_free;
            const bool water = IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE) && !cursor_free;
            if (dig || rock || water) {
                if (const auto hit = world.cast(camera.eye, camera.frame().ahead, kReach)) {
                    if (dig) world.fill(hit->point, 1.5, static_cast<std::uint8_t>(terrain::DeepMaterial::Air));
                    if (rock) world.fill(hit->before, 0.9, static_cast<std::uint8_t>(terrain::DeepMaterial::Rock));
                    if (water) world.fill(hit->before, 1.2, static_cast<std::uint8_t>(terrain::DeepMaterial::Water));
                }
            }
            if (IsKeyPressed(KEY_F5)) world.save();

            const double started = GetTime();
            world.update(camera, static_cast<double>(GetScreenWidth()) / std::max(1, GetScreenHeight()),
                         GetRenderHeight(), [&](const ChunkKey& key) { return renderer.holds(key); });
            renderer.sync(world);

            BeginDrawing();
            ClearBackground(BLACK);
            renderer.draw(world, camera, DeepLight{sun_at(hour, camera.eye)}, world.in_water(camera.eye));
            total_ms += 1000.0 * (GetTime() - started);
            if (options.ui) {
                const double height = world.height_over_ground(camera.eye);
                char text[512];
                std::snprintf(text, sizeof text,
                              "%d fps   %.1f m over the ground   %s %.1f m/s   %02d:%02d\n"
                              "%zu chunks drawn of %zu picked   %zu waiting   %zu generating   "
                              "%.1f M triangles   GPU %.0f MiB   held %.0f MiB   edits %zu",
                              GetFPS(), height, walking ? "walking" : "flying", speed,
                              static_cast<int>(std::fmod(hour + 24.0, 24.0)),
                              static_cast<int>(std::fmod(hour + 24.0, 1.0) * 60.0), world.drawn().size(),
                              world.picked().size(), renderer.waiting(), world.store().pending(),
                              static_cast<double>(renderer.triangles_drawn()) / 1e6,
                              static_cast<double>(renderer.bytes()) / 1048576.0,
                              static_cast<double>(world.store().held_bytes()) / 1048576.0,
                              world.edits().edit_count());
                DrawText(text, 12, 10, 18, RAYWHITE);
                // The climate of the ground under the eye.
                const Vec3 down = camera.eye.normalized();
                const double ground = world.terrain().elevation(down, 0);
                if (ground >= 0.0) {
                    const surface::BiomeClimate here = climate->climate_at(down, ground);
                    // The cell under the feet.
                    const auto hit = world.cast(camera.eye, -down, 20.0);
                    const char* under = hit ? terrain::to_string(static_cast<terrain::DeepMaterial>(
                                                  world.edits().contents(world.ball().cell_of(hit->cell))))
                                            : "-";
                    std::snprintf(text, sizeof text,
                                  "%s, %s   ground %.0f m   %.1f C mean, %.1f C in summer   %.1f mm of rain a day%s",
                                  surface::to_string(surface::classify_biome(here)), under, ground, here.mean_c,
                                  here.warmest_c, here.precipitation_mm_day, here.ice_sheet ? "   ice sheet" : "");
                } else {
                    std::snprintf(text, sizeof text, "sea   %.0f m deep", -ground);
                }
                DrawText(text, 12, 58, 18, RAYWHITE);
                DrawText("+", GetScreenWidth() / 2 - 5, GetScreenHeight() / 2 - 9, 20, RAYWHITE);
            }
            EndDrawing();
            ++frame;
            if (IsKeyPressed(KEY_F12)) TakeScreenshot("sphorex_deep.png");

            const bool settled = !world.picking() && world.store().pending() == 0 && renderer.waiting() == 0 &&
                                 world.drawn().size() == world.picked().size();
            if (options.deep_turns > 0) {
                // Timed turns: once all is in, a quarter turn to the right.
                ++turn_frames;
                if (!world.picking()) {
                    const auto all_in = [&](std::size_t n) {
                        for (std::size_t i = 0; i < n; ++i) if (!renderer.holds(world.picked()[i])) return false;
                        return true;
                    };
                    if (window_at < 0.0 && all_in(world.in_window())) window_at = GetTime() - turn_started;
                    if (seen_at < 0.0 && all_in(world.seen())) seen_at = GetTime() - turn_started;
                }
                if (settled && turn_frames > 2) {
                    const double took = GetTime() - turn_started;
                    std::printf("%s: the window in after %.2f s, with its margin %.2f s, all %.2f s; %d frames "
                                "(%.0f a second); %zu chunks, %zu in the window, %zu seen\n",
                                turns == 0 ? "start" : "turn", window_at, seen_at, took, turn_frames,
                                turn_frames / took, world.picked().size(), world.in_window(), world.seen());
                    std::fflush(stdout);
                    if (turns++ == options.deep_turns) break;
                    camera.turn(std::numbers::pi / 2.0, 0.0);
                    turn_started = GetTime();
                    turn_frames = 0;
                    seen_at = window_at = -1.0;
                }
            }
            if (!options.screenshot.empty() && (settled || frame > 3000) && frame > 2) {
                TakeScreenshot(options.screenshot.c_str());
                break;
            }
            if (benchmark && frame >= options.benchmark_frames) {
                std::printf("%d frames, %.2f ms of work each; %zu chunks, %.1f M triangles\n", frame,
                            total_ms / frame, world.drawn().size(),
                            static_cast<double>(renderer.triangles_drawn()) / 1e6);
                break;
            }
        }
        world.save();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "sphorex_viewer: %s\n", e.what());
        CloseWindow();
        return 1;
    }
    CloseWindow();
    return 0;
}

}  // namespace sphorex::viewer
