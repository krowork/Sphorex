// Sphorex Viewer — the timings of a deep planet (--deep-turns, --deep-fly):
// what they move, frame by frame, and what they tell once done.
#pragma once

#include "render/deep_renderer.hpp"
#include "scene/deep_camera.hpp"
#include "scene/deep_world.hpp"

#include <raylib.h>

#include <array>
#include <cstddef>
#include <vector>

namespace sphorex::viewer {

/// --deep-turns: once all is in, turns a quarter to the right, and tells
/// how long the chunks in the window, those of its margin and all took.
class TurnTimer {
public:
    explicit TurnTimer(int turns) : turns_(turns), started_(GetTime()) {}

    /// After each frame; true once it has turned as many times as asked.
    bool after_frame(DeepWorld& world, const DeepRenderer& renderer, DeepCamera& camera, bool all_in);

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
    void move(DeepCamera& camera, const DeepWorld& world, double dt) const;

    /// After each frame, with when it began, its scene was made and it was
    /// drawn (GetTime()); true once it has flown long enough.
    bool after_frame(DeepWorld& world, const DeepRenderer& renderer, bool all_in, double began, double scene,
                     double drawn);

private:
    /// The GPU's milliseconds so far, and frames timed: of the shadows, the
    /// ground and the rest.
    struct Gpu {
        std::array<double, 3> ms{};
        std::array<std::size_t, 3> frames{};
    };
    static Gpu gpu_of(const DeepRenderer& renderer);

    void report(DeepWorld& world, const DeepRenderer& renderer, double seconds) const;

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

}  // namespace sphorex::viewer
