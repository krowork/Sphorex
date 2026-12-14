// Sphorex Viewer — owns the scene and keeps it up to date as the time runs: the
// climate colours, the ice on the water and the clouds, each at its own pace.
// Free of any windowing dependency, like scene.hpp: it tells what has changed,
// for the renderer to upload.
#pragma once

#include "clock.hpp"
#include "scene.hpp"
#include "scene_layers.hpp"

#include <functional>
#include <future>
#include <optional>
#include <utility>

namespace sphorex::viewer {

/// What refresh() has changed of the scene.
struct SceneChanges {
    bool colors = false;  ///< Scene::colors
    bool clouds = false;  ///< Scene::cloud_layer, with its rain
};

class SceneUpdater {
public:
    /// `now`: the real time, in seconds from any origin.
    explicit SceneUpdater(std::function<double()> now) : now_(std::move(now)) {}
    ~SceneUpdater() { drop_jobs(); }
    SceneUpdater(const SceneUpdater&) = delete;  // the jobs read scene_
    SceneUpdater& operator=(const SceneUpdater&) = delete;

    [[nodiscard]] const Scene& scene() const { return scene_; }

    /// Builds the scene of these settings at the clock's time, reusing what it
    /// can of the one before. Throws as build_scene(), and the scene is then
    /// still the one before.
    void rebuild(const ViewSettings& settings, const SimClock& clock);

    /// Moves the scene to the clock's time: to be called every frame.
    /// `show_sky`: the clouds or their rain are drawn; else they are not kept
    /// up to date.
    SceneChanges refresh(const SimClock& clock, bool show_sky);

    /// How far the clouds have turned from the ones before (CloudFace::before)
    /// into those of the scene: from 0 to 1.
    [[nodiscard]] double cloud_fade() const;

private:
    /// Waits for what is being worked out, if anything, and drops it: it
    /// reads the scene, which must not be replaced before.
    void drop_jobs();
    /// Frees the clouds that new ones replaced on another thread (at the
    /// finest depths that takes a frame), from the next refresh(): in the
    /// frame that shows the new ones, the threads that copy them to the GPU
    /// would wait for the memory being freed.
    void let_go();

    /// Climate snapshot shown by the colours, in half snapshots (changes as
    /// the time runs; -1 without a climate).
    [[nodiscard]] long long climate_color_key(const SimClock& clock) const;

    /// Keeps the colours up to date: another thread works them out
    /// (color_job_), the water's or the climate's, one at a time since each
    /// starts from the other's, and a later frame shows the result. Returns
    /// whether there are new ones to show.
    bool refresh_colors(const SimClock& clock);

    /// Begins to recolour the planet if the climate colours are out of date,
    /// at most ten times a second.
    void begin_climate_colors(const SimClock& clock);

    /// Moves the clouds and their rain to the current time, at most fifteen
    /// times a second, and when the time goes slowly every ten simulated
    /// minutes (but at least every two seconds).
    /// Every column samples the clouds and their cells are rebuilt: another
    /// thread does it (cloud_job_) and a later frame shows the result, once
    /// the clouds shown have faded in. Each fade lasts about as long as the
    /// next clouds take, so that one follows another and the clouds seem to
    /// move without a stop. Returns whether there are new ones to show.
    bool refresh_clouds(const SimClock& clock, bool show_sky);

    /// Begins to freeze and thaw the sea, rivers and lakes with the seasons, at
    /// most four times a second and when at least a day has passed. Returns
    /// whether it did.
    bool begin_water(const SimClock& clock);

    std::function<double()> now_;
    Scene scene_;
    std::future<std::optional<CloudUpdate>> cloud_job_;  ///< reads scene_
    std::future<std::optional<ColorUpdate>> color_job_;  ///< reads scene_
    std::optional<CloudUpdate> replaced_;  ///< clouds that new ones replaced, to be freed
    std::future<void> letting_go_;         ///< frees them

    double cloud_update_time_ = -10.0;
    std::optional<double> cloud_ready_time_;  ///< when cloud_job_ was seen to be done
    double cloud_seconds_ = 0.0;              ///< what the clouds take to work out, of late
    double fade_begin_ = -10.0;               ///< the clouds shown fade in from then
    double fade_end_ = -10.0;                 ///< to then
    double water_update_time_ = -10.0;
    double climate_recolor_time_ = -10.0;
    long long climate_key_ = -1;  ///< climate_color_key() of the colours shown or being worked out
    long long storm_hour_ = 0;    ///< SimClock::storm_hour() of their moment
};

}  // namespace sphorex::viewer
