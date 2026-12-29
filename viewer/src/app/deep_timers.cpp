// The timings of a deep planet: see deep_timers.hpp.
#include "app/deep_timers.hpp"

#include <algorithm>
#include <cstdio>
#include <numbers>

namespace sphorex::viewer {

bool TurnTimer::after_frame(DeepWorld& world, const DeepRenderer& renderer, DeepCamera& camera, bool all_in) {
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

void FlyTimer::move(DeepCamera& camera, const DeepWorld& world, double dt) const {
    if (!flying()) return;
    camera.move(speed_ * dt, 0.0, 0.0);
    camera.turn(kTurn * dt, 0.0);
    // Towards its height over the ground, in about half a second.
    const double over = world.height_over_ground(camera.eye);
    camera.eye = camera.eye + camera.eye.normalized() * ((kHeightM - over) * std::min(1.0, 2.0 * dt));
}

bool FlyTimer::after_frame(DeepWorld& world, const DeepRenderer& renderer, bool all_in, double began, double scene,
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

FlyTimer::Gpu FlyTimer::gpu_of(const DeepRenderer& renderer) {
    const std::array<const GpuTimer*, 3> timers{&renderer.gpu_shadows(), &renderer.gpu_ground(),
                                                &renderer.gpu_rest()};
    Gpu out;
    for (std::size_t i = 0; i < 3; ++i) {
        out.ms[i] = timers[i]->total_ms();
        out.frames[i] = timers[i]->count();
    }
    return out;
}

void FlyTimer::report(DeepWorld& world, const DeepRenderer& renderer, double seconds) const {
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

}  // namespace sphorex::viewer
