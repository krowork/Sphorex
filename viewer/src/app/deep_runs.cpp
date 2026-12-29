// The runs of a deep planet that end on their own: see deep_runs.hpp.
#include "app/deep_runs.hpp"

#include "render/screenshot.hpp"

#include <raylib.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <optional>

namespace sphorex::viewer {

namespace {

/// Has all that is picked been made and sent to the GPU, and drawn, and all
/// that casts shadows on it?
/// Drawn are the very chunks picked, not only as many: the chunks drawn
/// are worked out before the meshes made last are sent (DeepRenderer::sync()),
/// so in the frame they are sent a coarser one still stands in for each
/// of them (chunks_to_draw()), and one standing in for one keeps the count.
/// The coarsest of the backdrop, with cells thicker than the planet, leave
/// a hole where they stand in: a dark wedge in a picture of the planet from
/// orbit.
bool settled(const DeepWorld& world, const DeepRenderer& renderer) {
    return !world.picking() && world.store().pending() == 0 && renderer.waiting() == 0 &&
           world.drawn() == world.picked() && world.casting_all() && !renderer.shadows_changing();
}

/// Are the clouds made and on the GPU, if there are any?
bool sky_in(const RunScene& scene) {
    return scene.sky == nullptr || (scene.sky->map() && !scene.sky->making() && !scene.renderer.sky_changing());
}

/// Is the map of the ground around made, if it is shown?
bool minimap_in(const RunScene& scene) { return scene.minimap == nullptr || scene.minimap->settled(); }

}  // namespace

bool timed_of(const Options& options) {
    return options.benchmark_frames > 0 || options.deep_turns > 0 || options.fly_speed > 0.0;
}

DeepRun::DeepRun(const Options& options)
    : options_(options),
      started_(GetTime()),
      turns_(options.deep_turns),
      fly_(options.fly_speed),
      recorder_(options) {}

void DeepRun::move(DeepCamera& camera, const DeepWorld& world, double dt) const {
    if (options_.record_frames > 0) return;
    if (options_.fly_speed > 0.0) fly_.move(camera, world, dt);
}

DeepRun::After DeepRun::after_frame(const RunScene& scene, const FrameTimes& times) {
    ++frame_;
    total_ms_ += 1000.0 * (times.drawn - times.began);
    const bool all_in = settled(scene.world, scene.renderer) && sky_in(scene) && minimap_in(scene);
    if (options_.deep_turns > 0 && turns_.after_frame(scene.world, scene.renderer, scene.eye.camera, all_in)) {
        return {.over = true, .moved = {}};
    }
    if (options_.fly_speed > 0.0 &&
        fly_.after_frame(scene.world, scene.renderer, all_in, times.began, times.scene, times.drawn)) {
        return {.over = true, .moved = {}};
    }
    if (options_.record_frames > 0) return record(scene, all_in);
    if (!options_.screenshot.empty()) return {.over = screenshot(scene, all_in), .moved = {}};
    if (options_.benchmark_frames > 0 && frame_ >= options_.benchmark_frames) {
        report_benchmark(scene);
        return {.over = true, .moved = {}};
    }
    return {};
}

/// --record: saves the frame once it is due and makes the next move; over
/// once all are saved, or one could not be.
DeepRun::After DeepRun::record(const RunScene& scene, bool all_in) {
    const std::optional<std::filesystem::path> picture = recorder_.due(all_in);
    if (!picture) return {.over = !all_in && stuck(scene, "record", recorder_.next().string()), .moved = {}};
    std::filesystem::create_directories(options_.record_dir);
    if (!save_screenshot(picture->string())) {
        status_ = 1;
        return {.over = true, .moved = {}};
    }
    if (recorder_.saved()) return {.over = true, .moved = {}};
    const DeepRecorder::Moved moved = recorder_.step({.world = scene.world,
                                                      .camera = scene.eye.camera,
                                                      .walker = scene.walker,
                                                      .t_days = scene.t_days,
                                                      .orbit = scene.eye.orbit(),
                                                      .iso = scene.eye.iso(),
                                                      .maps = scene.maps,
                                                      .waves_s = &scene.waves_s,
                                                      .left_eye = scene.eye.left()});
    loading_.restart();
    return {.over = false, .moved = moved};
}

/// --screenshot, after each frame: saves it once all is in, however long
/// that takes, but gives up without a picture if the loading is stuck.
/// True once over.
bool DeepRun::screenshot(const RunScene& scene, bool all_in) {
    if (!all_in || frame_ <= 2) return !all_in && stuck(scene, "screenshot", options_.screenshot);
    if (!save_screenshot(options_.screenshot)) status_ = 1;
    return true;
}

/// After each frame that a picture waits in: is the loading stuck? Then
/// it tells what is missing, and the exit status is 1.
bool DeepRun::stuck(const RunScene& scene, const char* run, const std::string& picture) {
    const DeepWorld& world = scene.world;
    const DeepRenderer& renderer = scene.renderer;
    const std::size_t pending = world.store().pending(), waiting = renderer.waiting();
    const bool shadows = world.casting_all() && !renderer.shadows_changing();
    const bool sky = sky_in(scene);
    const bool map = minimap_in(scene);
    const LoadingWatch::Progress progress{world.pick_work().picks,
                                          world.store().work_done().jobs,
                                          pending,
                                          waiting,
                                          world.drawn().size(),
                                          renderer.sky_waiting(),
                                          static_cast<std::size_t>(sky) + (scene.sky && scene.sky->making() ? 2 : 0),
                                          static_cast<std::size_t>(map)};
    if (!loading_.stuck(progress, GetTime())) return false;
    const auto in = [](bool is) { return is ? "in" : "not in"; };
    std::fprintf(stderr,
                 "%s: %s not saved: nothing more has come in for %.0f s (%zu chunks to make, %zu to send to the "
                 "GPU, %zu drawn of %zu picked; the shadows %s, the sky %s, the map of the ground %s)\n",
                 run, picture.c_str(), LoadingWatch::kStuckS, pending, waiting, world.drawn().size(),
                 world.picked().size(), in(shadows), in(sky), in(map));
    status_ = 1;
    return true;
}

void DeepRun::report_benchmark(const RunScene& scene) const {
    const GpuTimer& ground = scene.renderer.gpu_ground();
    std::printf("%d frames, %.2f ms of work each, %.2f ms in all with the GPU's (%.2f ms of it the "
                "ground's); %zu chunks, %.1f M triangles\n",
                frame_, total_ms_ / frame_, 1000.0 * (GetTime() - started_) / frame_,
                ground.total_ms() / static_cast<double>(std::max<std::size_t>(ground.count(), 1)),
                scene.world.drawn().size(), static_cast<double>(scene.renderer.triangles_drawn()) / 1e6);
}

}  // namespace sphorex::viewer
