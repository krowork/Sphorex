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
//   I              to the isometric view, and back: the ground from above
//                  aslant, nearly without perspective. The left button and
//                  the wheel do as in orbit, from over the clouds down through
//                  them to the trees; Q and E turn the view a quarter, and the
//                  right button dragged, freely
//   right click    open the palette (deep_palette.hpp), to choose the shape
//                  and the material of a cell, or to erase; again, or a click
//                  out of it, close it
//   left click     what was chosen there, shown at the bottom: put that cell
//                  against what is looked at, or take away the one looked at,
//                  or a ball there
//   middle click   put water
//   R              slope the cell looked at: its top down towards the eye
//                  (a ramp up from it); Shift R, its bottom (a ceiling's
//                  slope); again, back to whole
//   N              the music of the season under the eye on or off
//   M              in orbit, a map of the climate over the planet: the
//                  temperature, the rain, the clouds, the winds or the
//                  sea's currents, then none (deep_maps.hpp)
//   T / Y          the time later / earlier, an hour a second (else it goes
//                  on as the clock's)
//   F5             save the edits (also on leaving)
//   F12            screenshot
//
// The controls are on the screen only after Esc, and the numbers at the bottom
// left only with --hud. The switch in the top left
// corner goes from camera to camera, as O and I do; a slider under it sets the
// zoom: in orbit, the height over the sea, in the isometric view, how far the
// ground is, and on the surface, the binoculars'.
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
#include "deep_hud.hpp"
#include "deep_loading.hpp"
#include "deep_maps.hpp"
#include "deep_maps_draw.hpp"
#include "deep_palette.hpp"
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
#include <sphorex/view.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

constexpr int kWindowWidth = 1360;
constexpr int kWindowHeight = 860;
constexpr double kReach = 12.0;  // m: what the mouse reaches
/// The balls that --record-dig digs, and the middle button fills with water
/// (radii, m).
constexpr double kDigRadius = 1.5;
constexpr double kWaterRadius = 1.2;
/// The hour at the start, unless --time says when.
constexpr double kStartHour = 10.0;
/// How fast PageUp and PageDown zoom: the zoom grows by this share a second.
constexpr double kZoomPerSecond = 1.5;
constexpr double kHudRefreshS = 0.2;  // how often its numbers are taken again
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
/// From above, the left button let go within this of where it was pressed
/// (px) is a click, not a drag.
constexpr float kClickPx = 4.0f;
/// In the isometric view, the right button dragged turns it by this much a
/// pixel (rad); PageUp and PageDown move it as so many notches of the wheel a
/// second.
constexpr double kIsoTurnPerPixel = 0.005;
constexpr double kIsoNotchesPerSecond = 4.0;
/// Come up from the isometric view, the orbit's window widens in about this (s).
constexpr double kWidenEaseS = 0.5;
/// Once the cursor is taken, the mouse does not look for this many frames:
/// what it moved to the middle of the window is not a look.
constexpr int kLookSkipFrames = 2;
/// The maps of the climate fade in from orbit between these heights over
/// the sea (m): nearer, the eye sees the ground.
constexpr double kMapLeastM = 2.0e5;
constexpr double kMapFullM = 1.0e6;
/// --record: a frame is saved once all in view is in, or after this many
/// frames of waiting; the tracers of a map drift this long (s) between two.
constexpr int kRecordWaitFrames = 1500;
constexpr double kRecordTracerS = 1.0 / 15.0;
/// --record-walk: a walk is made in steps of at most this long (s).
constexpr double kWalkStepS = 0.05;
/// Where the panel's button saves the parameters.
constexpr const char* kParamsFile = "planet.params";
/// Vivaldi's Four Seasons, one folder or file for each (see music.hpp).
constexpr const char* kMusic = "music";

constexpr auto kAir = static_cast<std::uint8_t>(terrain::DeepMaterial::Air);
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
    input.turn = 0.5 * std::numbers::pi * ((IsKeyPressed(KEY_E) ? 1.0 : 0.0) - (IsKeyPressed(KEY_Q) ? 1.0 : 0.0));
    if (!cursor_free) {
        const Vector2 d = GetMouseDelta();
        input.look_x = d.x / zoom;
        input.look_y = d.y / zoom;
    }
    if (!panel_has_mouse) input.wheel = GetMouseWheelMove();
    return input;
}

/// Digs a ball where the centre of the view meets the ground within reach.
/// True if it did.
bool dig(DeepWorld& world, const DeepCamera& camera) {
    const auto hit = world.cast_to_dig(camera.eye, camera.frame().ahead, kReach);
    if (!hit) return false;
    world.fill(hit->point, kDigRadius, kAir);
    return true;
}

/// Puts the cell chosen in the palette against what was hit, or takes away
/// the cell hit, or a ball around there. Nothing solid goes where the body is. True if it did.
bool use_tool(DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker, const DeepWorld::Hit& hit,
              const CellTool& tool) {
    const Vec3 ahead = camera.frame().ahead;
    if (tool.erase && tool.erase_m > 0.0) return world.fill(hit.point, 0.5 * tool.erase_m, kAir) > 0;
    if (tool.erase) return world.put(world.filler_at(hit), kAir, CellShape::Normal, ahead);
    const std::optional<DeepCellId> room = world.room_at(hit);
    if (!room) return false;
    const auto contents = static_cast<std::uint8_t>(tool.material);
    if (contents != kWater && walker.occupies(world, camera, *room)) return false;
    return world.put(*room, contents, tool.shape, ahead);
}

/// Does what the palette has chosen, puts water, or slopes a cell, where the
/// mouse's buttons and R ask, at what the eye looks at within reach. True if
/// it did.
bool edit(DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker, const CellTool& tool) {
    const bool use = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const bool water = IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE);
    const bool slope = IsKeyPressed(KEY_R);
    if (!use && !water && !slope) return false;
    const Vec3 ahead = camera.frame().ahead;
    const auto hit = (use && tool.erase) || slope ? world.cast_to_dig(camera.eye, ahead, kReach)
                                                  : world.cast(camera.eye, ahead, kReach);
    if (!hit) return false;
    bool changed = false;
    if (use) changed = use_tool(world, camera, walker, *hit, tool);
    if (water) changed = world.fill(hit->before, kWaterRadius, kWater) > 0 || changed;
    if (slope) {
        const bool top = !IsKeyDown(KEY_LEFT_SHIFT) && !IsKeyDown(KEY_RIGHT_SHIFT);
        changed = world.slope(hit->cell, camera.eye, top) || changed;
    }
    return changed;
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

/// Has all that is picked been made and sent to the GPU, and drawn, and all
/// that casts shadows on it?
/// Drawn are the very chunks picked, not only as many: the chunks drawn
/// are worked out before the meshes made last are sent (update_scene()),
/// so in the frame they are sent a coarser one still stands in for each
/// of them (chunks_to_draw()), and one standing in for one keeps the count.
/// The coarsest of the backdrop, with cells thicker than the planet, leave
/// a hole where they stand in: a dark wedge in a picture of the planet from
/// orbit.
bool settled(DeepWorld& world, const DeepRenderer& renderer) {
    return !world.picking() && world.store().pending() == 0 && renderer.waiting() == 0 &&
           world.drawn() == world.picked() && world.casting_all() && !renderer.shadows_changing();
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

/// --deep-fly: once all is in, flies ahead for kSeconds, kHeightM over the
/// ground, turning slowly, and tells how long the frames took, what of the
/// window was missing on average and how much the chunks' workers worked.
class FlyTimer {
public:
    static constexpr double kSeconds = 20.0;
    static constexpr double kHeightM = 60.0;
    static constexpr double kTurn = 0.1;  ///< rad/s, to the right

    explicit FlyTimer(double speed) : speed_(speed) {}

    [[nodiscard]] bool flying() const noexcept { return started_ >= 0.0; }

    /// The eye's move in a frame; none until it flies.
    void move(DeepCamera& camera, const DeepWorld& world, double dt) const {
        if (!flying()) return;
        camera.move(speed_ * dt, 0.0, 0.0);
        camera.turn(kTurn * dt, 0.0);
        // Towards its height over the ground, in about half a second.
        const double over = world.height_over_ground(camera.eye);
        camera.eye = camera.eye + camera.eye.normalized() * ((kHeightM - over) * std::min(1.0, 2.0 * dt));
    }

    /// After each frame, with when it began, its scene was made and it was
    /// drawn (GetTime()); true once it has flown long enough.
    bool after_frame(DeepWorld& world, const DeepRenderer& renderer, bool all_in, double began, double scene,
                     double drawn) {
        const double now = GetTime();
        if (!flying()) {
            if (all_in && ++settled_frames_ > 2) {
                started_ = last_ = now;
                work_ = world.store().work_done();
                picks_ = world.pick_work();
                gpu_ = gpu_of(renderer);
            }
            return false;
        }
        frames_ms_.push_back(1000.0 * (now - last_));
        last_ = now;
        scene_ms_ += 1000.0 * (scene - began);
        draw_ms_ += 1000.0 * (drawn - scene);
        triangles_ += static_cast<double>(renderer.triangles_drawn());
        // Of the last chunks picked (newer ones may be on their way).
        if (world.in_window() > 0) {
            std::size_t missing = 0;
            for (std::size_t i = 0; i < world.in_window(); ++i) missing += renderer.holds(world.picked()[i]) ? 0u : 1u;
            missing_ += static_cast<double>(missing) / static_cast<double>(world.in_window());
            ++missing_frames_;
        }
        if (now - started_ < kSeconds) return false;
        report(world, renderer, now - started_);
        return true;
    }

private:
    /// The GPU's milliseconds so far, and frames timed: of the shadows, the
    /// ground and the rest.
    struct Gpu {
        std::array<double, 3> ms{};
        std::array<std::size_t, 3> frames{};
    };
    static Gpu gpu_of(const DeepRenderer& renderer) {
        const std::array<const GpuTimer*, 3> timers{&renderer.gpu_shadows(), &renderer.gpu_ground(),
                                                    &renderer.gpu_rest()};
        Gpu out;
        for (std::size_t i = 0; i < 3; ++i) {
            out.ms[i] = timers[i]->total_ms();
            out.frames[i] = timers[i]->count();
        }
        return out;
    }

    void report(DeepWorld& world, const DeepRenderer& renderer, double seconds) const {
        std::vector<double> sorted = frames_ms_;
        std::ranges::sort(sorted);
        const auto n = static_cast<double>(sorted.size());
        const auto at = [&](double p) {
            return sorted[std::min(sorted.size() - 1, static_cast<std::size_t>(p * n))];
        };
        // Frames of more than one and a half of 60 a second: one missed.
        const auto late = std::ranges::count_if(sorted, [](double ms) { return ms > 25.0; });
        const terrain::ChunkStore::Work work = world.store().work_done();
        const double jobs = static_cast<double>(work.jobs - work_.jobs);
        const double busy = work.seconds - work_.seconds;
        const DeepWorld::PickWork picked = world.pick_work();
        const double picks = static_cast<double>(picked.picks - picks_.picks);
        const Gpu gpu = gpu_of(renderer);
        std::array<double, 3> gpu_ms{};
        for (std::size_t i = 0; i < 3; ++i) {
            const auto frames = static_cast<double>(gpu.frames[i] - gpu_.frames[i]);
            gpu_ms[i] = frames > 0.0 ? (gpu.ms[i] - gpu_.ms[i]) / frames : 0.0;
        }
        std::printf("fly: %.0f m/s for %.1f s, %.0f frames, %.1f a second; frame ms p50 %.2f p90 %.2f p99 %.2f "
                    "max %.2f, %.1f%% over 25 ms; scene %.2f ms, draw %.2f ms a frame; %.1f%% of the window "
                    "missing; %.2f M triangles; %.0f chunks a second, workers %.0f%% busy (%.1f ms each); "
                    "%.1f picks a second (%.1f ms each); GPU %.2f ms a frame (shadows %.2f, ground %.2f, rest %.2f)\n",
                    speed_, seconds, n, n / seconds, at(0.5), at(0.9), at(0.99), sorted.back(),
                    100.0 * static_cast<double>(late) / n, scene_ms_ / n, draw_ms_ / n,
                    100.0 * missing_ / std::max(1, missing_frames_), triangles_ / n / 1e6, jobs / seconds,
                    100.0 * busy / (seconds * static_cast<double>(world.store().threads())),
                    jobs > 0.0 ? 1000.0 * busy / jobs : 0.0, picks / seconds,
                    picks > 0.0 ? 1000.0 * (picked.seconds - picks_.seconds) / picks : 0.0,
                    gpu_ms[0] + gpu_ms[1] + gpu_ms[2], gpu_ms[0], gpu_ms[1], gpu_ms[2]);
        std::fflush(stdout);
    }

    double speed_;
    int settled_frames_ = 0;
    double started_ = -1.0, last_ = 0.0;
    terrain::ChunkStore::Work work_;  ///< done when it began
    DeepWorld::PickWork picks_;       ///< made when it began
    Gpu gpu_;                         ///< timed when it began
    std::vector<double> frames_ms_;
    double scene_ms_ = 0.0, draw_ms_ = 0.0, triangles_ = 0.0, missing_ = 0.0;
    int missing_frames_ = 0;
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
    /// On what load_planet() made.
    DeepApp(const Options& options, Loaded loaded)
        : options_(options),
          benchmark_(options.benchmark_frames > 0),
          // The time runs as the clock's, but for pictures and timings.
          still_(still_of(options)),
          planet_(std::move(loaded.planet)),
          world_(std::move(loaded.world)),
          renderer_(options.deep_params.view),
          camera_(loaded.camera),
          left_eye_(camera_),
          least_orbit_m_(kOrbitOverSky * options.deep_params.ground.sky_m),
          always_free_(!options.screenshot.empty() || benchmark_ || options.deep_turns > 0 || options.fly_speed > 0.0 ||
                       options.record_frames > 0),
          max_fps_(options.deep_params.max_fps),
          benchmark_started_(GetTime()),
          turns_(options.deep_turns),
          fly_(options.fly_speed),
          panel_(DeepSettings{.params = options.deep_params}, world_->ball().radius()) {
        if (!renderer_.load_stars(asset_path(kStarMap).c_str())) std::fprintf(stderr, "no star map: %s\n", kStarMap);
        sky_ = make_sky(planet_, *world_, options, options.deep_params);
        camera_.set_zoom(options.surface_zoom);
        left_eye_ = camera_;
        // On foot from the start, but over water, and for pictures and
        // timings, which stay where they are put.
        walker_.set_walking((!still_ && !world_->covered_by_water(camera_.eye.normalized())) ||
                            options.record_walk_m > 0.0);
        if (planet_.models.climate) {
            maps_.emplace(planet_.models.climate, planet_.models.config.tectonics.seed);
            maps_->set_layer(options.map);
        }
        t_days_ = options.time_set ? options.time_days
                                   : time_at_hour(*planet_.models.star_system, options.time_days, camera_.eye, kStartHour);
        if (options.deep_orbit) {
            orbit_.emplace();
            orbit_->start(camera_, world_->terrain().sea_radius(), least_orbit_m_, true);
            orbit_->step(camera_, DeepInput{}, 0.0);
            camera_.fovy = DeepCamera::kWideFovy;  // the zoom is the binoculars', on the surface
        } else if (options.deep_iso_m > 0.0) {
            iso_.emplace();
            iso_->start(camera_, *world_, options.deep_iso_m, true);
            iso_->step(camera_, *world_, DeepInput{}, GetScreenHeight(), 0.0);
        }
        renderer_.draw_shadows_at_once(!options.screenshot.empty() || options.record_frames > 0);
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
            scene_done_ = GetTime();
            const DeepLight light = frame_light(dt);
            BeginDrawing();
            ClearBackground(BLACK);
            // Blurred far on the surface, and flying down to it.
            const bool surface = !iso_ && (!orbit_ || orbit_->height() < orbit_->least_m());
            renderer_.draw(*world_, camera_, light, world_->in_water(camera_.eye), surface);
            draw_map(dt);
            drawn_ = GetTime();
            frame_began_ = started;
            total_ms_ += 1000.0 * (drawn_ - started);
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
    [[nodiscard]] bool timed() const { return benchmark_ || options_.deep_turns > 0 || options_.fly_speed > 0.0; }

    /// Keeps the frames in step with the screen (frame_pace()), each shown
    /// for a whole number of its refreshes on average, as max_fps_ asks;
    /// again when it or the screen's refresh change (the window moved to
    /// another screen). raylib's timer keeps that pace, with the vsync of
    /// every refresh: a swap interval of more than one, which would keep it
    /// exactly, dropped to a frame or two a second under XWayland with the
    /// NVIDIA driver.
    void pace_frames() {
        if (timed()) {
            if (options_.fly_fps > 0 && paced_fps_ < 0.0) {
                paced_fps_ = options_.fly_fps;
                SetTargetFPS(options_.fly_fps);
            }
            return;
        }
        const int hz = GetMonitorRefreshRate(GetCurrentMonitor());
        if (hz == paced_hz_ && max_fps_ == paced_fps_) return;
        paced_hz_ = hz;
        paced_fps_ = max_fps_;
        const FramePace pace = frame_pace(max_fps_, hz);
        SetTargetFPS(static_cast<int>(std::lround(pace.fps > 0.0 ? pace.fps : 60.0)));
        panel_.set_screen_hz(hz);
    }

    /// The cursor is free with the controls or the palette shown, seen from
    /// above (in orbit, isometric), and for pictures and
    /// timings; else the view follows the mouse.
    void update_cursor() {
        const bool free = always_free_ || controls_ || palette_.is_open() || from_above();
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

    [[nodiscard]] DeepCameraMode camera_mode() const {
        return orbit_ ? DeepCameraMode::Orbit : iso_ ? DeepCameraMode::Isometric : DeepCameraMode::Surface;
    }
    /// In orbit or in the isometric view: the eye is off the surface, and the
    /// mouse moves the planet under it.
    [[nodiscard]] bool from_above() const { return orbit_.has_value() || iso_.has_value(); }

    /// To a camera, or from it back to the surface.
    void toggle_camera(DeepCameraMode mode) { set_camera(camera_mode() == mode ? DeepCameraMode::Surface : mode); }

    /// To another camera (O, I, or the switch): to the surface, back to where
    /// the eye was; to the others, over where it is.
    void set_camera(DeepCameraMode to) {
        const DeepCameraMode from = camera_mode();
        if (to == from) return;
        palette_.set_open(false);
        if (from == DeepCameraMode::Surface) left_eye_ = camera_;
        if (to == DeepCameraMode::Surface) {
            orbit_.reset();
            iso_.reset();
            camera_ = left_eye_;  // with its zoom
        } else if (to == DeepCameraMode::Orbit) {
            iso_.reset();
            orbit_.emplace();
            // Up from the ground (or the water) under the eye.
            const terrain::DeepTerrain& terrain = world_->terrain();
            const double ground = terrain.sea_radius() + world_->surface_elevation(camera_.eye.normalized());
            orbit_->start(camera_, terrain.sea_radius(), least_orbit_m_, false, ground);
            camera_.focus_m = 0.0;
            // The zoom is the binoculars', on the surface.
            if (from == DeepCameraMode::Surface) camera_.fovy = DeepCamera::kWideFovy;
        } else {
            // From orbit, as far as it goes, over the clouds.
            const double distance = orbit_ ? DeepIso::kMostM : DeepIso::kStartM;
            orbit_.reset();
            iso_.emplace();
            iso_->start(camera_, *world_, distance);
        }
        pressed_ = false;
        update_cursor();
    }

    DeepCameraView camera_view() const {
        if (orbit_) {
            return DeepCameraView{.mode = DeepCameraMode::Orbit,
                                  .height_m = orbit_->height_asked(),
                                  .least_m = orbit_->least_m(),
                                  .most_m = orbit_->most_m()};
        }
        if (iso_) {
            return DeepCameraView{.mode = DeepCameraMode::Isometric,
                                  .height_m = iso_->distance_asked(),
                                  .least_m = DeepIso::kLeastM,
                                  .most_m = DeepIso::kMostM};
        }
        return DeepCameraView{.zoom = camera_.zoom(), .most_zoom = DeepCamera::kMostZoom};
    }

    /// Esc, and the controls on the screen while they are shown. False if
    /// they asked to leave.
    bool handle_controls() {
        // Esc shows the controls and frees the cursor to click them, so the
        // view stops following the mouse; again, it hides them all. With the
        // palette open, it closes it.
        if (IsKeyPressed(KEY_ESCAPE) && palette_.is_open()) {
            palette_.set_open(false);
            update_cursor();
        } else if (IsKeyPressed(KEY_ESCAPE)) {
            controls_ = !controls_;
            if (!controls_) {
                panel_.set_open(false);
                panel_.set_help_open(false);
            }
            update_cursor();
        }
        panel_has_mouse_ = false;
        if (!options_.ui) return true;
        handle_palette();
        PanelMouse mouse;
        if (controls_) {
            mouse = {GetMousePosition(), IsMouseButtonPressed(MOUSE_BUTTON_LEFT), IsMouseButtonDown(MOUSE_BUTTON_LEFT),
                     GetMouseWheelMove()};
        }
        const DeepCameraInput camera_asked = camera_controls_.handle(mouse, camera_view());
        if (camera_asked.mode) set_camera(*camera_asked.mode);
        if (camera_asked.height_m && orbit_) orbit_->set_height(*camera_asked.height_m);
        if (camera_asked.height_m && iso_) iso_->set_distance(*camera_asked.height_m);
        if (camera_asked.zoom && !from_above()) camera_.set_zoom(*camera_asked.zoom);
        const DeepPanelInput asked = panel_.handle(mouse, GetScreenWidth());
        panel_has_mouse_ = panel_has_mouse_ || asked.captures || camera_asked.captures;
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

    /// The palette, on the surface: the right button opens and closes it, and
    /// while it is open the mouse is its own, also for the click that closes it.
    void handle_palette() {
        if (from_above() || controls_ || always_free_) return;
        const bool was_open = palette_.is_open();
        if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
            palette_.set_open(!was_open);
        } else if (was_open) {
            palette_.handle({GetMousePosition(), IsMouseButtonPressed(MOUSE_BUTTON_LEFT)}, GetScreenWidth(),
                            GetScreenHeight());
        }
        panel_has_mouse_ = was_open || palette_.is_open();
        update_cursor();
    }

    /// The clock (T and Y move it by hand), and the music of its season.
    void advance_time(double dt) {
        if (!still_) t_days_ += panel_.settings().time_rate * dt / 86400.0;
        if (IsKeyDown(KEY_T)) t_days_ += dt / 24.0;
        if (IsKeyDown(KEY_Y)) t_days_ -= dt / 24.0;
        if (IsKeyPressed(KEY_N)) panel_.set_music(!panel_.settings().music);
        if (music_) {
            std::optional<Season> season;
            if (panel_.settings().music) season = calendar_date(*planet_.models.star_system, t_days_, camera_.eye).season;
            music_->update(season, dt);
        }
    }

    /// The eye: to orbit and back, the zoom, and its moves; on the surface,
    /// the mouse's edits.
    void move(double dt) {
        if (maps_ && IsKeyPressed(KEY_M)) maps_->set_layer(next_layer(maps_->layer()));
        if (options_.record_frames > 0) return;  // record_step() moves it
        if (options_.fly_speed > 0.0) {
            fly_.move(camera_, *world_, dt);
            return;
        }
        if (IsKeyPressed(KEY_O)) toggle_camera(DeepCameraMode::Orbit);
        if (IsKeyPressed(KEY_I)) toggle_camera(DeepCameraMode::Isometric);
        if (orbit_) {
            DeepInput input = read_input(true, panel_has_mouse_, 1.0);
            orbit_mouse(input);
            orbit_->step(camera_, input, dt);
            if (orbit_->landed()) land();
            // Come from the isometric view, its window is still narrow.
            if (camera_.fovy != DeepCamera::kWideFovy) {
                camera_.fovy += (DeepCamera::kWideFovy - camera_.fovy) * (1.0 - std::exp(-dt / kWidenEaseS));
                if (DeepCamera::kWideFovy - camera_.fovy < 1e-3) camera_.fovy = DeepCamera::kWideFovy;
            }
            return;
        }
        if (iso_) {
            DeepInput input = read_input(true, panel_has_mouse_, 1.0);
            input.wheel += kIsoNotchesPerSecond * dt * axis(KEY_PAGE_UP, KEY_PAGE_DOWN);
            iso_mouse(input);
            iso_->step(camera_, *world_, input, GetScreenHeight(), dt);
            if (iso_->landed()) land();
            return;
        }
        // PageUp and PageDown zoom, as binoculars do, on the surface.
        double zoom = camera_.zoom();
        if (IsKeyDown(KEY_PAGE_UP)) zoom *= 1.0 + kZoomPerSecond * dt;
        if (IsKeyDown(KEY_PAGE_DOWN)) zoom /= 1.0 + kZoomPerSecond * dt;
        camera_.set_zoom(zoom);
        walker_.step(*world_, camera_, read_input(!mouse_looks(), panel_has_mouse_, camera_.zoom()), dt);
        if (!cursor_free_ && !panel_has_mouse_ && edit(*world_, camera_, walker_, palette_.tool())) roof_.forget();
        if (world_->flow(dt)) roof_.forget();
    }

    /// From above, the left button: dragged, it moves the planet (`input`'s
    /// look); clicked, returns where, from the window's centre (each from -1
    /// to 1 across it, y up). Not on the controls.
    std::optional<std::array<double, 2>> drag_or_click(DeepInput& input) {
        const Vector2 at = GetMousePosition();
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !panel_has_mouse_) {
            pressed_ = true;
            dragging_ = false;
            pressed_at_ = last_at_ = at;
        }
        if (!pressed_) return std::nullopt;
        if (!dragging_ && std::hypot(at.x - pressed_at_.x, at.y - pressed_at_.y) > kClickPx) dragging_ = true;
        if (dragging_) {
            input.look_x = at.x - last_at_.x;
            input.look_y = at.y - last_at_.y;
            last_at_ = at;
        }
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return std::nullopt;
        pressed_ = false;
        if (dragging_) return std::nullopt;
        const double w = std::max(1, GetScreenWidth()), h = std::max(1, GetScreenHeight());
        return std::array{2.0 * at.x / w - 1.0, 1.0 - 2.0 * at.y / h};
    }

    static double window_aspect() {
        return static_cast<double>(std::max(1, GetScreenWidth())) / std::max(1, GetScreenHeight());
    }

    /// In the isometric view: the right button dragged turns it, and a click
    /// of the left one flies down to stand where it was.
    void iso_mouse(DeepInput& input) {
        if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) && !panel_has_mouse_) {
            input.turn += kIsoTurnPerPixel * GetMouseDelta().x;
        }
        const auto click = drag_or_click(input);
        if (!click || iso_->flying()) return;
        const auto place = DeepIso::pick(camera_, *world_, (*click)[0], (*click)[1], window_aspect());
        if (place) iso_->land_at(camera_, *world_, *place, options_.deep_params.height_m);
    }

    /// In orbit: a click flies over where it was, and down.
    void orbit_mouse(DeepInput& input) {
        const auto click = drag_or_click(input);
        if (!click) return;
        const auto place = orbit_->pick(camera_, (*click)[0], (*click)[1], window_aspect());
        if (!place) return;
        // To stand on the ground there, or over the water.
        const terrain::DeepTerrain& terrain = world_->terrain();
        const double ground = terrain.sea_radius() + world_->surface_elevation(place->normalized());
        orbit_->fly_to(*place, ground, options_.deep_params.height_m);
    }

    /// The flight down from above is over: the eye is on the surface where it
    /// landed, walking on land and flying over the water.
    void land() {
        orbit_.reset();
        iso_.reset();
        camera_.focus_m = 0.0;
        // The view follows the mouse at once: the controls, if shown, go.
        controls_ = false;
        panel_.set_open(false);
        panel_.set_help_open(false);
        camera_.fovy = DeepCamera::kWideFovy;
        walker_.set_walking(!world_->covered_by_water(camera_.eye.normalized()));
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
            weather_light(*world_, sky_.get(), camera_, planet_.models.star_system->star_direction(t_days_), roof_, sunlight_, haze_, dt);
        light.sun_angle = planet_.models.star_system->star_angular_radius(t_days_);
        const star::StarSystem::BodyAxes axes = planet_.models.star_system->body_axes(t_days_);
        light.star_axes = {axes.x, axes.y, axes.z};
        if (const std::shared_ptr<const star::Moon>& moon = planet_.models.moon) {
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
        int under = kMargin;  // the tool's line goes over the numbers
        if (options_.hud) {
            // Its numbers a few times a second: some of them lock the store, or
            // look at the terrain under the eye.
            if (const double now = GetTime(); now - hud_at_ >= kHudRefreshS) {
                hud_ = hud_lines(*world_, renderer_, camera_, walker_, orbit_ ? &*orbit_ : nullptr, iso_ ? &*iso_ : nullptr,
                                 *planet_.climate, *planet_.models.star_system, t_days_, sky_.get());
                hud_at_ = now;
            }
            under += draw_hud(hud_);
        }
        if (!from_above()) {
            if (!palette_.is_open()) draw_aim();
            palette_.draw_tool(GetScreenWidth(), GetScreenHeight() - under);
            palette_.draw(GetMousePosition(), GetScreenWidth(), GetScreenHeight());
        }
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
        if (procgen::same_ground(wanted.ground, panel_.applied().params.ground)) {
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
        const double planet = procgen::deep_planet_cost(planet_.models.config, wanted.ground, &planet_);
        remaking_ = std::make_unique<Background<NewGround>>(
            [this, wanted, planet, camera = camera_, window = window_shape()](ProgressSpan progress) {
                ProgressStages stages(progress, planet + kWorldCost + kFirstPicksCost);
                NewGround out;
                out.planet = make_planet(planet_.models.config, wanted, &planet_, stages.next(nullptr, planet));
                (void)stages.next("world", kWorldCost);
                out.world = make_world(out.planet, wanted);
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
            planet_ = std::move(made.planet);
            sky_ = make_sky(planet_, *world_, options_, remade_params_);
            if (!from_above()) keep_height(camera_, *world_, eye_height);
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

    /// The map of the climate over the planet, from orbit, and its legend
    /// (with or without the rest of the text). Its tracers drift with the
    /// frames, but for pictures, where they stand still, and records, where
    /// they drift between their frames.
    void draw_map(double dt) {
        if (!maps_ || maps_->layer() == ClimateLayer::None || !orbit_) return;
        maps_->update(t_days_);
        if (!still_) maps_->advance(dt);
        const double opacity = std::clamp((orbit_->height() - kMapLeastM) / (kMapFullM - kMapLeastM), 0.0, 1.0);
        draw_climate_map(*maps_, camera_, world_->terrain().sea_radius(), opacity);
        if (opacity > 0.0) {
            const CalendarDate date = calendar_date(*planet_.models.star_system, t_days_);
            char text[96];
            std::snprintf(text, sizeof text, "year %lld, month %d, day %d", date.year + 1, date.month, date.day);
            draw_map_legend(*maps_, text, !options_.ui);
        }
    }

    /// --record: once all is in (and a few frames after the last move),
    /// saves the frame and makes the next move; true once all are saved.
    bool record(bool all_in) {
        ++record_waited_;
        if (record_waited_ < 3 || (!all_in && record_waited_ < kRecordWaitFrames)) return false;
        if (record_saved_ == 0) std::filesystem::create_directories(options_.record_dir);
        char name[32];
        std::snprintf(name, sizeof name, "frame_%04d.png", record_saved_);
        if (!save_screenshot((std::filesystem::path(options_.record_dir) / name).string())) {
            status_ = 1;
            return true;
        }
        record_waited_ = 0;
        if (++record_saved_ >= options_.record_frames) return true;
        record_step();
        return false;
    }

    /// The move between two frames of a record: the time, digging, a walk
    /// and a turn on the ground, a spin or the flight down in orbit, and the
    /// tracers' drift.
    void record_step() {
        t_days_ += options_.record_hours / 24.0;
        constexpr double kDegree = std::numbers::pi / 180.0;
        if (orbit_ && options_.record_land_s > 0.0) {
            // Down to where the eye stood before orbit, looking as it did.
            if (!orbit_->flying()) {
                const terrain::DeepTerrain& terrain = world_->terrain();
                const Vec3 place = left_eye_.eye.normalized();
                const double ground = terrain.sea_radius() + world_->surface_elevation(place);
                orbit_->fly_to(place, ground, options_.deep_params.height_m, left_eye_.heading, left_eye_.pitch);
            }
            orbit_->step(camera_, DeepInput{}, options_.record_land_s);
            if (orbit_->landed()) land();
        } else if (orbit_) {
            if (options_.record_spin_deg != 0.0) orbit_->spin(camera_, options_.record_spin_deg * kDegree);
        } else {
            bool dug = false;
            for (int i = 0; i < options_.record_digs; ++i) dug = dig(*world_, camera_) || dug;
            // All the water that runs in, before the frame.
            while (!world_->still()) world_->flow(1.0);
            if (dug) roof_.forget();
            if (options_.record_walk_m > 0.0) {
                // On foot, along the heading, as W does, at the walker's speed.
                const double seconds = options_.record_walk_m / walker_.speed();
                const int steps = std::max(1, static_cast<int>(std::ceil(seconds / kWalkStepS)));
                DeepInput ahead;
                ahead.forward = 1.0;
                for (int i = 0; i < steps; ++i) walker_.step(*world_, camera_, ahead, seconds / steps);
            }
            camera_.turn(options_.record_turn_deg * kDegree, 0.0);
        }
        if (maps_) maps_->advance(kRecordTracerS);
    }

    /// After each frame: has the screenshot, the timing or the turns asked
    /// for been done?
    bool done() {
        const bool all_in = settled(*world_, renderer_) &&
                            (!sky_ || (sky_->map() && !sky_->making() && !renderer_.sky_changing()));
        if (options_.deep_turns > 0 && turns_.after_frame(*world_, renderer_, camera_, all_in)) return true;
        if (options_.fly_speed > 0.0 && fly_.after_frame(*world_, renderer_, all_in, frame_began_, scene_done_, drawn_)) {
            return true;
        }
        if (options_.record_frames > 0) return record(all_in);
        if (!options_.screenshot.empty() && (all_in || frame_ > 3000) && frame_ > 2) {
            if (!save_screenshot(options_.screenshot)) status_ = 1;
            return true;
        }
        if (benchmark_ && frame_ >= options_.benchmark_frames) {
            const GpuTimer& ground = renderer_.gpu_ground();
            std::printf("%d frames, %.2f ms of work each, %.2f ms in all with the GPU's (%.2f ms of it the "
                        "ground's); %zu chunks, %.1f M triangles\n",
                        frame_, total_ms_ / frame_, 1000.0 * (GetTime() - benchmark_started_) / frame_,
                        ground.total_ms() / static_cast<double>(std::max<std::size_t>(ground.count(), 1)),
                        world_->drawn().size(), static_cast<double>(renderer_.triangles_drawn()) / 1e6);
            return true;
        }
        return false;
    }

    const Options& options_;
    const bool benchmark_;
    const bool still_;
    procgen::DeepPlanet planet_;
    std::unique_ptr<DeepWorld> world_;
    DeepRenderer renderer_;
    std::unique_ptr<DeepClouds> sky_;

    DeepCamera camera_;
    DeepCamera left_eye_;              ///< the eye left on the surface, to go back to
    std::optional<DeepOrbit> orbit_;   ///< in orbit (O)
    std::optional<DeepIso> iso_;       ///< in the isometric view (I); never with orbit_
    const double least_orbit_m_;
    DeepWalker walker_;
    double t_days_ = 0.0;
    double sunlight_ = 1.0;
    double haze_ = 0.0;  ///< how much of the cloud's haze the eye sees, eased
    RoofOver roof_;

    const bool always_free_;           ///< for pictures and timings
    bool cursor_free_ = true;          ///< as a window opens
    int look_skip_ = 0;                ///< frames the mouse does not look yet
    /// From above, the left button pressed (where, and where it was in the last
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
    double frame_began_ = 0.0, scene_done_ = 0.0, drawn_ = 0.0;  ///< the last frame's (GetTime())
    std::vector<std::string> hud_;  ///< hud_lines(), as last taken
    double hud_at_ = -1e9;          ///< when (GetTime())
    const double benchmark_started_;
    TurnTimer turns_;
    FlyTimer fly_;
    int status_ = 0;
    int record_saved_ = 0;   ///< frames of --record saved
    int record_waited_ = 0;  ///< frames since the last was saved
    std::optional<ClimateMaps> maps_;  ///< the maps of the climate (M), with its models

    DeepPanel panel_;
    CellPalette palette_;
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
    const bool timed = options.benchmark_frames > 0 || options.deep_turns > 0 || options.fly_speed > 0.0;
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | (timed ? 0 : FLAG_VSYNC_HINT));
    InitWindow(kWindowWidth, kWindowHeight, "Sphorex Viewer - deep planet");
    std::printf("GPU: %s\n", gpu_name());
    SetExitKey(KEY_NULL);

    int status = 0;
    try {
        // The planet is made on a thread of its own, while the window says
        // how far it has gone; closed meanwhile, it stops it and leaves.
        auto loading = std::make_unique<Background<Loaded>>(
            [&options, window = window_shape()](ProgressSpan progress) { return load_planet(options, window, progress); });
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
