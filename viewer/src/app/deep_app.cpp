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
//                  or a ball there. Its outline shows on the cell: white on
//                  the one to take away, green where one would go, red if
//                  the body is in the way
//   middle click   put water
//   R              slope the cell looked at: its top down towards the eye
//                  (a ramp up from it); Shift R, its bottom (a ceiling's
//                  slope); again, back to whole
//   N              the music of the season under the eye on or off
//   B              the sounds of the planet on or off: the wind, the rain,
//                  the rivers, the coast, the sea and the steps
//   M              in orbit, a map of the climate over the planet: the
//                  temperature, the rain, the clouds, the winds or the
//                  sea's currents, then none (deep_maps.hpp); on the surface
//                  and in the isometric view, the map of the ground around,
//                  at the bottom right, on or off (minimap.hpp)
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
// time's speed, the sounds, the music, the water and the air, which change
// at once, and the detail and the terrain, which its Apply button makes
// again (a new world, on another terrain); its Save button saves them all, with every
// planet parameter, to planet.params, and the edits. The icon beside it
// leaves, saving the edits.
#include "app/deep_app.hpp"

#include "app/assets.hpp"
#include "app/themes.hpp"
#include "app/deep_hud.hpp"
#include "app/deep_loading.hpp"
#include "app/deep_remake.hpp"
#include "app/audio_device.hpp"
#include "app/music.hpp"
#include "app/sounds.hpp"
#include "render/deep_maps_draw.hpp"
#include "render/deep_renderer.hpp"
#include "render/gl_calls.hpp"
#include "render/minimap_draw.hpp"
#include "render/screenshot.hpp"
#include "scene/background.hpp"
#include "scene/calendar.hpp"
#include "scene/cell_outline.hpp"
#include "scene/deep_clouds.hpp"
#include "scene/deep_controls.hpp"
#include "scene/deep_eye.hpp"
#include "scene/deep_maps.hpp"
#include "scene/deep_record.hpp"
#include "scene/deep_world.hpp"
#include "scene/extension.hpp"
#include "scene/frame_pace.hpp"
#include "scene/minimap.hpp"
#include "scene/parameter_file.hpp"
#include "scene/soundscape.hpp"
#include "ui/deep_palette.hpp"
#include "ui/deep_panel.hpp"
#include "ui/ui.hpp"

#include <raylib.h>
#include <sphorex/view.hpp>

#include <algorithm>
#include <array>
#include <atomic>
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
/// The balls of water that the middle button puts (radius, m).
constexpr double kWaterRadius = 1.2;
/// The outlines of the cell the left button would take away, of the one it
/// would put, and of that where the body is in its way.
constexpr Color kEraseColor{255, 255, 255, 235};
constexpr Color kPutColor{130, 255, 150, 235};
constexpr Color kBlockedColor{255, 90, 80, 235};
/// The times of the year the trees' leaves are taken at: some five days each.
constexpr double kTreeSteps = 72.0;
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
/// Once the cursor is taken, the mouse does not look for this many frames:
/// what it moved to the middle of the window is not a look.
constexpr int kLookSkipFrames = 2;
/// The maps of the climate fade in from orbit between these heights over
/// the sea (m): nearer, the eye sees the ground.
constexpr double kMapLeastM = 2.0e5;
constexpr double kMapFullM = 1.0e6;
/// Where the panel's button saves the parameters.
constexpr const char* kParamsFile = "planet.params";
/// Vivaldi's Four Seasons, one folder or file for each (see music.hpp).
constexpr const char* kMusic = "music";
/// The recordings of the steps (scene/step_recordings.hpp).
constexpr const char* kSteps = "steps";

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

/// What the left button would do: the cell it takes away or puts.
struct Aim {
    DeepWorld::Hit hit;
    DeepCellId cell;
    CellShape shape = CellShape::Normal;  ///< the cell's, or that of the one put
    bool allowed = true;  ///< false where the body is, for something solid
};

/// What a tool would act on, where the eye looks within reach: the cell hit,
/// or the one against it where a new one goes. None if there is none.
std::optional<Aim> aim_at(const DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker,
                          const CellTool& tool) {
    const Vec3 ahead = camera.frame().ahead;
    const auto hit = tool.erase ? world.cast_to_dig(camera.eye, ahead, kEditReachM)
                                : world.cast(camera.eye, ahead, kEditReachM);
    if (!hit) return std::nullopt;
    if (tool.erase) {
        const DeepCellId cell = world.filler_at(*hit);
        return Aim{*hit, cell, world.shape(cell)};
    }
    const std::optional<DeepCellId> room = world.room_at(*hit);
    if (!room) return std::nullopt;
    const SphericalTri t = world.ball().triangle(*room);
    const bool water = tool.material == terrain::DeepMaterial::Water;
    return Aim{*hit, *room, turned_shape({t.a, t.b, t.c}, tool.shape, ahead),
               water || !walker.occupies(world, camera, *room)};
}

/// Puts the cell chosen in the palette against what was hit, or takes away
/// the cell hit, or a ball around there. Nothing solid goes where the body is.
/// How it sounds, if it did.
std::optional<CellSound> use_tool(DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker,
                                  const CellTool& tool) {
    const std::optional<Aim> aim = aim_at(world, camera, walker, tool);
    if (!aim || !aim->allowed) return std::nullopt;
    const Vec3 ahead = camera.frame().ahead;
    if (!tool.erase) {
        const auto material = static_cast<std::uint8_t>(tool.material);
        if (!world.put(aim->cell, material, tool.shape, ahead)) return std::nullopt;
        return CellSound{.put = true};
    }
    const bool many = tool.erase_m > 0.0;
    const bool done = many ? world.fill(aim->hit.point, 0.5 * tool.erase_m, kAir) > 0
                           : world.put(aim->cell, kAir, CellShape::Normal, ahead);
    return done ? std::optional(CellSound{.many = many}) : std::nullopt;
}

/// Marks what the left button would do: the open faces of the cell it would
/// take away, with the ball around there if it is one, or the whole of the
/// cell it would put, in red where the body is in the way.
void draw_target(const DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker, const CellTool& tool) {
    const std::optional<Aim> aim = aim_at(world, camera, walker, tool);
    if (!aim) return;
    if (!tool.erase) {
        draw_outline(camera, cell_outline(world.ball(), aim->cell, aim->shape, camera.eye),
                     aim->allowed ? kPutColor : kBlockedColor);
        return;
    }
    const auto open = [&](const Vec3& p) {
        const std::uint8_t holds = world.contents(p);
        return holds == kAir || holds == kWater;
    };
    draw_outline(camera, cell_outline(world.ball(), aim->cell, aim->shape, camera.eye, open), kEraseColor);
    if (tool.erase_m > 0.0) {
        draw_outline(camera, ball_outline(aim->hit.point, 0.5 * tool.erase_m, camera.eye), kEraseColor);
    }
}

/// Does what the palette has chosen, puts water, or slopes a cell, where the
/// mouse's buttons and R ask, at what the eye looks at within reach. True if
/// it did; `sound` is of the cell it took away or put, if any.
bool edit(DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker, const CellTool& tool,
          std::optional<CellSound>& sound) {
    const Vec3 ahead = camera.frame().ahead;
    bool changed = false;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        sound = use_tool(world, camera, walker, tool);
        changed = sound.has_value();
    }
    if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE)) {
        const auto hit = world.cast(camera.eye, ahead, kEditReachM);
        if (hit && world.fill(hit->before, kWaterRadius, kWater) > 0) {
            sound = CellSound{.put = true, .many = true};
            changed = true;
        }
    }
    if (IsKeyPressed(KEY_R)) {
        const bool top = !IsKeyDown(KEY_LEFT_SHIFT) && !IsKeyDown(KEY_RIGHT_SHIFT);
        const auto hit = world.cast_to_dig(camera.eye, ahead, kEditReachM);
        changed = (hit && world.slope(hit->cell, camera.eye, top)) || changed;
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
                        RoofOver& roof, double& sunlight, double& haze, double dt, const Vec3& cloud_tint) {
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
        light.haze_color = Vec3{grey * cloud_tint.x, grey * cloud_tint.y, grey * cloud_tint.z};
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

/// Where the eye is at the start, with its zoom.
DeepCamera started_at(DeepCamera camera, const Options& options) {
    camera.set_zoom(options.surface_zoom);
    return camera;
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
          seasons_(std::move(loaded.seasons)),
          ice_step_(loaded.ice_step),
          theme_(open_theme(options.deep_params.view.theme)),
          renderer_(options.deep_params.view, theme_),
          eye_(started_at(loaded.camera, options), kOrbitOverSky * options.deep_params.ground.sky_m),
          always_free_(!options.screenshot.empty() || benchmark_ || options.deep_turns > 0 || options.fly_speed > 0.0 ||
                       options.record_frames > 0),
          max_fps_(options.deep_params.max_fps),
          benchmark_started_(GetTime()),
          turns_(options.deep_turns),
          fly_(options.fly_speed),
          recorder_(options),
          panel_(DeepSettings{.params = options.deep_params}, world_->ball().radius(), list_themes(themes_folder())) {
        palette_.set_theme(theme_);
        give_seasons();
        if (!renderer_.load_stars(asset_path(kStarMap).c_str())) std::fprintf(stderr, "no star map: %s\n", kStarMap);
        sky_ = make_sky(planet_, *world_, options, options.deep_params);
        // On foot from the start, but over water, and for pictures and
        // timings, which stay where they are put.
        walker_.set_walking((!still_ && !world_->covered_by_water(eye_.camera.eye.normalized())) ||
                            options.record_walk_m > 0.0);
        if (planet_.models.climate) {
            maps_.emplace(planet_.models.climate, planet_.models.config.tectonics.seed);
            maps_->set_layer(options.map);
        }
        t_days_ = loaded.t_days;
        season_trees();
        season_ice();
        if (options.deep_orbit) {
            eye_.start_in_orbit(*world_);
        } else if (options.deep_iso_m > 0.0) {
            eye_.start_isometric(*world_, options.deep_iso_m, GetScreenHeight());
        }
        renderer_.draw_shadows_at_once(!options.screenshot.empty() || options.record_frames > 0);
        update_cursor();
        // The sounds of the planet and the music of the seasons, but for
        // pictures and timings.
        if (!still_) {
            audio_.emplace();
            if (audio_->ready()) sounds_.emplace(*audio_, asset_path(kSteps));
            music_.emplace(asset_path(kMusic), *audio_);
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
            hear(dt);
            if (IsKeyPressed(KEY_F5)) world_->save();

            const double started = GetTime();
            update_scene();
            scene_done_ = GetTime();
            const DeepLight light = frame_light(dt);
            BeginDrawing();
            ClearBackground(BLACK);
            // Blurred far on the surface, and flying down to it.
            renderer_.draw(*world_, eye_.camera, light, world_->in_water(eye_.camera.eye), eye_.near_surface());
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
        const bool free = always_free_ || controls_ || palette_.is_open() || eye_.from_above();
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

    /// To a camera, or from it back to the surface.
    void toggle_camera(DeepCameraMode mode) { set_camera(eye_.mode() == mode ? DeepCameraMode::Surface : mode); }

    /// To another camera (O, I, or the switch).
    void set_camera(DeepCameraMode to) {
        if (to == eye_.mode()) return;
        palette_.set_open(false);
        eye_.go_to(to, *world_);
        season_trees();
        pressed_ = false;
        update_cursor();
    }

    DeepCameraView camera_view() const {
        if (const DeepOrbit* orbit = eye_.orbit()) {
            return DeepCameraView{.mode = DeepCameraMode::Orbit,
                                  .height_m = orbit->height_asked(),
                                  .least_m = orbit->least_m(),
                                  .most_m = orbit->most_m()};
        }
        if (const DeepIso* iso = eye_.iso()) {
            return DeepCameraView{.mode = DeepCameraMode::Isometric,
                                  .height_m = iso->distance_asked(),
                                  .least_m = DeepIso::kLeastM,
                                  .most_m = DeepIso::kMostM};
        }
        return DeepCameraView{.zoom = eye_.camera.zoom(), .most_zoom = DeepCamera::kMostZoom};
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
        if (camera_asked.height_m && eye_.orbit()) eye_.orbit()->set_height(*camera_asked.height_m);
        if (camera_asked.height_m && eye_.iso()) eye_.iso()->set_distance(*camera_asked.height_m);
        if (camera_asked.zoom && !eye_.from_above()) eye_.camera.set_zoom(*camera_asked.zoom);
        const DeepPanelInput asked = panel_.handle(mouse, GetScreenWidth());
        panel_has_mouse_ = panel_has_mouse_ || asked.captures || camera_asked.captures ||
                           (cursor_free_ && shows_minimap() && MinimapDrawing::covers(GetMousePosition()));
        if (asked.quit) return false;
        for (const DeepTarget target : asked.changed) {
            if (target == DeepTarget::View) renderer_.set_view(panel_.settings().params.view);
            if (target == DeepTarget::Theme) change_theme();
            if (target == DeepTarget::Frames) max_fps_ = panel_.settings().params.max_fps;
        }
        // Apply was clicked: made again after this frame, which says so.
        if (asked.apply) {
            regenerate_ = true;
            if (!remaker_.running()) panel_.set_status("making it again...");
        }
        if (asked.save) panel_.set_status(save_all(options_, panel_.settings().params, *world_));
        return true;
    }

    /// The planet's seasons to the renderer, the first time a theme has colours
    /// for them, or the snow or the sea's ice is to be seen.
    void give_seasons() {
        if (!planet_.models.climate || !planet_.climate || !(renderer_.wants_seasons() || theme_.has_bare_trees() || view().sea_ice)) return;
        if (!seasons_) seasons_ = std::make_shared<const SeasonMap>(make_season_map(planet_.models, *planet_.climate));
        if (renderer_.wants_seasons()) renderer_.set_seasons(*seasons_);
    }

    /// All the trees with their leaves or bare, as the time of the year now
    /// has each: when the view changes for another. Between those, the chunks
    /// made as the eye moves have them by the time they are made at.
    void season_trees() {
        if (!planet_.leaves) return;
        const bool bare = seasons_ && theme_.has_bare_trees();
        const long step = bare ? std::lround(std::floor(t_days_ / seasons_->year_days * kTreeSteps)) : 0;
        const std::string of = bare ? theme_name_ + "/" + std::to_string(step) : "";
        if (of == trees_of_) return;
        trees_of_ = of;
        if (bare) {
            tree_days_->store(t_days_);
            planet_.leaves->set([map = seasons_, theme = theme_, days = tree_days_](
                                    terrain::DeepMaterial leaves, const Vec3& dir, double elevation_m) {
                const auto turn = year_turn(days->load(), map->year_days);
                return theme.in_leaf(leaves, season_shares(map->at(dir), elevation_m, map->lapse_k_per_km, turn));
            });
        } else {
            planet_.leaves->set({});
        }
        world_->renew_trees();
        roof_.forget();
    }

    const DeepView& view() const { return panel_.settings().params.view; }

    /// The sea's ice as the time of the year now has it, in steps: every
    /// chunk between two of them by the same time, so that they meet. While
    /// those of a step are being made, however fast the time goes, no other.
    void season_ice() {
        if (!planet_.sea_ice) return;
        const bool ice = seasons_ && view().sea_ice;
        const long step = ice ? ice_step(*seasons_, t_days_) : -1;
        if (step == ice_step_ || (ice_step_ >= 0 && step >= 0 && world_->store().pending() > 0)) return;
        ice_step_ = step;
        freeze_sea(planet_, seasons_, step);
        world_->renew_ice();
        water_around_.forget();
    }

    /// To the theme the panel has; if it cannot be read, back to the last one.
    void change_theme() {
        const std::string& name = panel_.settings().params.view.theme;
        try {
            theme_ = open_theme(name);
            theme_name_ = name;
            renderer_.set_theme(theme_);
            give_seasons();
            season_trees();
            palette_.set_theme(theme_);
            minimap_colors_ = std::make_shared<const MinimapColors>(theme_);
            panel_.set_status("theme: " + theme_.name);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "%s\n", e.what());
            panel_.set_status(e.what());
            panel_.set_theme(theme_name_);
        }
    }

    /// The palette, on the surface: the right button opens and closes it, and
    /// while it is open the mouse is its own, also for the click that closes it.
    void handle_palette() {
        if (eye_.from_above() || controls_ || always_free_) return;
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
        // In real time, however fast the planet's goes; still in pictures.
        if (!still_) waves_s_ += dt;
        if (IsKeyDown(KEY_T)) t_days_ += dt / 24.0;
        if (IsKeyDown(KEY_Y)) t_days_ -= dt / 24.0;
        if (IsKeyPressed(KEY_N)) panel_.set_music(!panel_.settings().music);
        if (music_) {
            std::optional<Season> season;
            if (panel_.settings().music) season = calendar_date(*planet_.models.star_system, t_days_, eye_.camera.eye).season;
            music_->update(season, dt);
        }
    }

    /// The sounds of what is around the eye, of its steps and of its edits.
    void hear(double dt) {
        if (IsKeyPressed(KEY_B)) panel_.set_sounds(!panel_.settings().sounds);
        const std::optional<CellSound> cell = std::exchange(edited_, std::nullopt);
        if (!sounds_) return;
        std::optional<Footfall> foot;
        SoundMix mix;
        if (panel_.settings().sounds) {
            const Vec3& eye = eye_.camera.eye;
            if (eye_.from_above()) {
                footsteps_ = {};
            } else {
                foot = footsteps_.step(*world_, eye_.camera, walker_, theme_, dt);
            }
            water_around_.look(*world_, eye);
            Surroundings around;
            around.over_ground_m = world_->height_over_ground(eye);
            around.over_sea_m = eye.length() - world_->terrain().sea_radius();
            around.under_water = world_->in_water(eye);
            around.right = eye_.camera.frame().right;
            around.river = water_around_.river(eye);
            around.coast = water_around_.coast(eye);
            around.sea = water_around_.sea(eye);
            if (sky_ && sky_->map()) {
                const WeatherPoint weather = sky_->weather_at(eye);
                around.wind_m_s = weather.wind.length();
                if (sky_->column_at(eye).at(around.over_sea_m) == static_cast<std::uint8_t>(SkyContents::Rain)) {
                    around.rain_mm_day = weather.rain_mm_day;
                    around.roofed = roof_.over(*world_, eye);
                }
            }
            mix = sound_mix(around);
            mix.volume = theme_.sounds;
        }
        sounds_->update(mix, foot, panel_.settings().sounds ? cell : std::nullopt);
    }

    /// The eye: to orbit and back, the zoom, and its moves; on the surface,
    /// the mouse's edits.
    void move(double dt) {
        if (IsKeyPressed(KEY_M)) {
            if (!eye_.orbit()) {
                minimap_on_ = !minimap_on_;
            } else if (maps_) {
                maps_->set_layer(next_layer(maps_->layer()));
            }
        }
        if (options_.record_frames > 0) return;  // recorder_ moves it
        if (options_.fly_speed > 0.0) {
            fly_.move(eye_.camera, *world_, dt);
            return;
        }
        if (IsKeyPressed(KEY_O)) toggle_camera(DeepCameraMode::Orbit);
        if (IsKeyPressed(KEY_I)) toggle_camera(DeepCameraMode::Isometric);
        if (eye_.from_above()) {
            move_above(dt);
            return;
        }
        // PageUp and PageDown zoom, as binoculars do, on the surface.
        double zoom = eye_.camera.zoom();
        if (IsKeyDown(KEY_PAGE_UP)) zoom *= 1.0 + kZoomPerSecond * dt;
        if (IsKeyDown(KEY_PAGE_DOWN)) zoom /= 1.0 + kZoomPerSecond * dt;
        eye_.camera.set_zoom(zoom);
        walker_.step(*world_, eye_.camera, read_input(!mouse_looks(), panel_has_mouse_, eye_.camera.zoom()), dt);
        if (!cursor_free_ && !panel_has_mouse_ &&
            edit(*world_, eye_.camera, walker_, palette_.tool(), edited_)) {
            roof_.forget();
        }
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

    /// From above: the left button dragged moves the planet, and a click flies
    /// down to stand where it was. In the isometric view, the right button
    /// dragged turns it.
    void move_above(double dt) {
        DeepInput input = read_input(true, panel_has_mouse_, 1.0);
        if (eye_.iso()) {
            input.wheel += kIsoNotchesPerSecond * dt * axis(KEY_PAGE_UP, KEY_PAGE_DOWN);
            if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) && !panel_has_mouse_) {
                input.turn += kIsoTurnPerPixel * GetMouseDelta().x;
            }
        }
        if (const auto click = drag_or_click(input)) {
            eye_.click(*world_, (*click)[0], (*click)[1], window_aspect(), options_.deep_params.height_m);
        }
        if (eye_.step(*world_, input, GetScreenHeight(), dt)) land();
    }

    /// The flight down from above is over: the eye is on the surface where it
    /// landed, walking on land and flying over the water.
    void land() {
        eye_.land();
        season_trees();
        // The view follows the mouse at once: the controls, if shown, go.
        controls_ = false;
        panel_.set_open(false);
        panel_.set_help_open(false);
        const Vec3 under = eye_.camera.eye.normalized();
        walker_.set_walking(!world_->covered_by_water(under) || world_->frozen_sea(under));
        pressed_ = false;
        update_cursor();
    }

    /// The chunks for the eye, and the clouds around it.
    void update_scene() {
        tree_days_->store(t_days_);
        season_ice();
        world_->update(eye_.camera, static_cast<double>(GetScreenWidth()) / std::max(1, GetScreenHeight()),
                       GetRenderHeight(), [&](const ChunkKey& key) { return renderer_.holds(key); });
        renderer_.sync(*world_);
        if (!sky_) return;
        // The clouds are all around the eye: their detail, as the backdrop's,
        // is that of the view without a zoom.
        sky_->update(eye_.camera.eye, pixels_per_radian(eye_.camera.wide_fovy(), GetRenderHeight()), t_days_, t_days_);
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
            weather_light(*world_, sky_.get(), eye_.camera, planet_.models.star_system->star_direction(t_days_), roof_,
                          sunlight_, haze_, dt, theme_.cloud_inside);
        light.t_days = t_days_;
        light.waves_s = waves_s_;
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
            light.sunlight *= moon->starlight_at(t_days_, eye_.camera.eye / 1000.0);
        }
        return light;
    }

    /// The map of the ground around: on the surface and in the isometric
    /// view, but for timings.
    bool shows_minimap() const { return options_.ui && minimap_on_ && !eye_.orbit() && !timed(); }

    void draw_minimap() {
        if (!shows_minimap()) return;
        const DeepIso* iso = eye_.iso();
        const Vec3 place = iso ? iso->focus() : eye_.camera.eye.normalized();
        const double radius_m =
            iso ? Minimap::radius_from(iso->distance_asked(), minimap_.radius_m()) : Minimap::kSurfaceM;
        minimap_.show({.terrain = planet_.terrain,
                       .colors = minimap_colors_,
                       .seasons = seasons_,
                       .snow = view().snow,
                       .t_days = t_days_,
                       .place = place},
                      radius_m);
        minimap_drawing_.draw(minimap_, place, eye_.camera.frame().ahead, world_->terrain().sea_radius());
    }

    /// The text over the picture, and the controls while they are shown.
    void draw_overlay() {
        if (!options_.ui) return;
        draw_minimap();
        int under = kMargin;  // the tool's line goes over the numbers
        if (options_.hud) {
            // Its numbers a few times a second: some of them lock the store, or
            // look at the terrain under the eye.
            if (const double now = GetTime(); now - hud_at_ >= kHudRefreshS) {
                hud_ = hud_lines(*world_, renderer_, eye_.camera, walker_, eye_.orbit(), eye_.iso(),
                                 *planet_.climate, *planet_.models.star_system, t_days_, sky_.get());
                hud_at_ = now;
            }
            under += draw_hud(hud_);
        }
        if (!eye_.from_above()) {
            if (!palette_.is_open()) {
                // Not while the cursor is on the controls: it acts on them.
                if (!controls_) draw_target(*world_, eye_.camera, walker_, palette_.tool());
                draw_aim();
            }
            palette_.draw_tool(GetScreenWidth(), GetScreenHeight() - under);
            palette_.draw(GetMousePosition(), GetScreenWidth(), GetScreenHeight());
        }
        if (remaker_.running()) {
            draw_progress(remaker_.stopping() ? "Stopping" : "Making the ground again", remaker_.progress());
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
        if (remaker_.running()) {
            remaker_.stop_to_start_again();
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
        remaker_.start(planet_, wanted, eye_.camera);
        return "making the ground again...";
    }

    /// Once what apply_panel() makes is done: puts it in place of the old
    /// ground and world, with the eye as high over the new ground as it was
    /// over the old, and the clouds made again over it; tells how it went.
    void take_remade() {
        if (!remaker_.done()) return;
        try {
            NewGround made = remaker_.take();
            const DeepEye::Heights heights = eye_.heights_over(*world_);
            sky_.reset();  // it holds the old terrain
            renderer_.forget_chunks();
            world_ = std::move(made.world);
            roof_.forget();
            water_around_.forget();
            planet_ = std::move(made.planet);
            renderer_.forget_seasons();
            seasons_.reset();
            trees_of_.clear();
            ice_step_ = -1;
            give_seasons();
            season_trees();
            sky_ = make_sky(planet_, *world_, options_, remaker_.params());
            eye_.keep_heights(*world_, heights);
            panel_.mark_applied(remaker_.params());
            char text[200];
            std::snprintf(text, sizeof text, "made the ground again in %.1f s", GetTime() - remaker_.started());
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
        if (remaker_.take_again()) panel_.set_status(apply_panel());
    }

    /// The map of the climate over the planet, from orbit, and its legend
    /// (with or without the rest of the text). Its tracers drift with the
    /// frames, but for pictures, where they stand still, and records, where
    /// they drift between their frames.
    void draw_map(double dt) {
        if (!maps_ || maps_->layer() == ClimateLayer::None || !eye_.orbit()) return;
        maps_->update(t_days_);
        if (!still_) maps_->advance(dt);
        const double opacity = std::clamp((eye_.orbit()->height() - kMapLeastM) / (kMapFullM - kMapLeastM), 0.0, 1.0);
        draw_climate_map(*maps_, eye_.camera, world_->terrain().sea_radius(), opacity);
        if (opacity > 0.0) {
            const CalendarDate date = calendar_date(*planet_.models.star_system, t_days_);
            char text[96];
            std::snprintf(text, sizeof text, "year %lld, month %d, day %d", date.year + 1, date.month, date.day);
            draw_map_legend(*maps_, text, !options_.ui);
        }
    }

    /// --record: saves the frame once it is due and makes the next move; true
    /// once all are saved, or one could not be.
    bool record(bool all_in) {
        const std::optional<std::filesystem::path> picture = recorder_.due(all_in);
        if (!picture) return false;
        std::filesystem::create_directories(options_.record_dir);
        if (!save_screenshot(picture->string())) {
            status_ = 1;
            return true;
        }
        if (recorder_.saved()) return true;
        const DeepRecorder::Moved moved = recorder_.step({.world = *world_,
                                                          .camera = eye_.camera,
                                                          .walker = walker_,
                                                          .t_days = t_days_,
                                                          .orbit = eye_.orbit(),
                                                          .iso = eye_.iso(),
                                                          .maps = maps_ ? &*maps_ : nullptr,
                                                          .waves_s = &waves_s_,
                                                          .left_eye = eye_.left()});
        if (moved.dug) roof_.forget();
        if (moved.landed) land();
        return false;
    }

    /// After each frame: has the screenshot, the timing or the turns asked
    /// for been done?
    bool done() {
        const bool all_in = settled(*world_, renderer_) &&
                            (!sky_ || (sky_->map() && !sky_->making() && !renderer_.sky_changing())) &&
                            (!shows_minimap() || minimap_.settled());
        if (options_.deep_turns > 0 && turns_.after_frame(*world_, renderer_, eye_.camera, all_in)) return true;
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
    /// The seasons of planet_, once a theme has some, and what its trees have
    /// their leaves by: the theme and the time of the year (empty: all have).
    std::shared_ptr<const SeasonMap> seasons_;
    std::string trees_of_;
    /// t_days_, for the threads that make the trees.
    long ice_step_ = -1;  ///< of season_ice(); -1: none
    std::shared_ptr<std::atomic<double>> tree_days_ = std::make_shared<std::atomic<double>>(0.0);
    Theme theme_;
    std::string theme_name_ = options_.deep_params.view.theme;  ///< that theme_ was read by
    DeepRenderer renderer_;
    std::unique_ptr<DeepClouds> sky_;

    DeepEye eye_;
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

    double waves_s_ = 0.0;  ///< how long the water's waves have drifted
    int frame_ = 0;
    double total_ms_ = 0.0;
    double frame_began_ = 0.0, scene_done_ = 0.0, drawn_ = 0.0;  ///< the last frame's (GetTime())
    std::vector<std::string> hud_;  ///< hud_lines(), as last taken
    double hud_at_ = -1e9;          ///< when (GetTime())
    const double benchmark_started_;
    TurnTimer turns_;
    FlyTimer fly_;
    int status_ = 0;
    DeepRecorder recorder_;  ///< of --record
    /// The map of the ground around (M).
    bool minimap_on_ = true;
    std::shared_ptr<const MinimapColors> minimap_colors_ = std::make_shared<const MinimapColors>(theme_);
    Minimap minimap_;
    MinimapDrawing minimap_drawing_;
    std::optional<ClimateMaps> maps_;  ///< the maps of the climate (M), with its models

    DeepPanel panel_;
    CellPalette palette_{extension().materials};
    DeepCameraControls camera_controls_;
    /// The device first: what plays on it goes before it.
    std::optional<AudioDevice> audio_;
    std::optional<SeasonMusic> music_;
    std::optional<PlanetSounds> sounds_;
    WaterAround water_around_;
    std::optional<CellSound> edited_;  ///< in this frame, to be heard
    Footsteps footsteps_;

    /// The ground that Apply makes again (see apply_panel()). Last: stopped
    /// before what it is made from goes.
    GroundRemaker remaker_;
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
