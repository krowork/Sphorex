// Sphorex Viewer — the ground made again by the panel's Apply, with the world
// on it, on a thread of its own while the frames go on with the old ones.
#pragma once

#include "app/deep_loading.hpp"
#include "scene/background.hpp"
#include "scene/deep_camera.hpp"
#include "scene/deep_params.hpp"
#include "scene/deep_world.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/progress.hpp>

#include <memory>
#include <utility>

namespace sphorex::viewer {

/// A ground made again, and the world on it.
struct NewGround {
    procgen::DeepPlanet planet;
    std::unique_ptr<DeepWorld> world;
};

class GroundRemaker {
public:
    /// Makes the ground of `wanted` and its world, with its first chunks for
    /// `camera` as it is now: once in place, it picks them again where the
    /// eye has gone, without waiting. What `old` has that stays the same is
    /// taken from it: it must stay as it is until take(). Not while running().
    void start(const procgen::DeepPlanet& old, const DeepParams& wanted, const DeepCamera& camera);
    /// Stops what is being made, for another to be made in its place (see
    /// take_again()).
    void stop_to_start_again();

    /// Is one being made, or done and not taken yet?
    [[nodiscard]] bool running() const noexcept { return making_ != nullptr; }
    /// While running(): was it asked to stop, and how far it has gone.
    [[nodiscard]] bool stopping() const noexcept { return making_->cancelled(); }
    [[nodiscard]] const Progress& progress() const noexcept { return making_->progress(); }
    [[nodiscard]] bool done() const noexcept { return making_ && making_->done(); }

    /// Once done(): what it made, or throws what stopped it (Cancelled if it
    /// was asked to). It is no longer running() then.
    [[nodiscard]] NewGround take();
    /// Whether another was asked for meanwhile, once.
    [[nodiscard]] bool take_again() noexcept { return std::exchange(again_, false); }

    /// The parameters of the last started, and when it was (GetTime()).
    [[nodiscard]] const DeepParams& params() const noexcept { return params_; }
    [[nodiscard]] double started() const noexcept { return started_; }

private:
    DeepParams params_;
    double started_ = 0.0;
    bool again_ = false;
    std::unique_ptr<Background<NewGround>> making_;
};

}  // namespace sphorex::viewer
