// Sphorex Viewer — the runs of a deep planet that end on their own: a picture
// (--screenshot), a record (--record) and the timings (--benchmark,
// --deep-turns, --deep-fly).
#pragma once

#include "app/deep_timers.hpp"
#include "render/deep_renderer.hpp"
#include "scene/deep_clouds.hpp"
#include "scene/deep_controls.hpp"
#include "scene/deep_eye.hpp"
#include "scene/deep_maps.hpp"
#include "scene/deep_record.hpp"
#include "scene/deep_world.hpp"
#include "scene/loading_watch.hpp"
#include "scene/minimap.hpp"
#include "scene/options.hpp"

#include <string>

namespace sphorex::viewer {

/// Whether the options ask for a timing, which takes all the frames it can.
[[nodiscard]] bool timed_of(const Options& options);

/// What a run looks at after each frame, and what it moves.
struct RunScene {
    DeepWorld& world;
    const DeepRenderer& renderer;
    const DeepClouds* sky = nullptr;   ///< null: without clouds
    const Minimap* minimap = nullptr;  ///< null: not shown
    DeepEye& eye;
    DeepWalker& walker;
    ClimateMaps* maps = nullptr;  ///< null: the planet has none
    double& t_days;
    double& waves_s;
};

/// When a frame began, its scene was made and it was drawn (GetTime()).
struct FrameTimes {
    double began = 0.0, scene = 0.0, drawn = 0.0;
};

/// The run that the options ask for, if any: without one it never ends.
class DeepRun {
public:
    /// The options must outlive it. The timings count from here.
    explicit DeepRun(const Options& options);

    /// Whether it moves the eye itself, instead of the keys and the mouse.
    [[nodiscard]] bool moves_eye() const { return options_.record_frames > 0 || options_.fly_speed > 0.0; }
    /// The eye's move in a frame of --deep-fly; a record moves it after each
    /// of its pictures (after_frame()).
    void move(DeepCamera& camera, const DeepWorld& world, double dt) const;

    struct After {
        bool over = false;           ///< the run is done, or could not be
        DeepRecorder::Moved moved;   ///< what a record did between two pictures
    };
    /// After each frame: saves the picture that is due, makes the next move
    /// or tells the timings.
    After after_frame(const RunScene& scene, const FrameTimes& times);

    /// The exit status: 1 once a picture could not be saved.
    [[nodiscard]] int status() const noexcept { return status_; }

private:
    After record(const RunScene& scene, bool all_in);
    bool screenshot(const RunScene& scene, bool all_in);
    bool stuck(const RunScene& scene, const char* run, const std::string& picture);
    void report_benchmark(const RunScene& scene) const;

    const Options& options_;
    int frame_ = 0;
    double total_ms_ = 0.0;  ///< of work, in all the frames
    const double started_;
    TurnTimer turns_;
    FlyTimer fly_;
    LoadingWatch loading_;   ///< of --screenshot and --record
    DeepRecorder recorder_;  ///< of --record
    int status_ = 0;
};

}  // namespace sphorex::viewer
