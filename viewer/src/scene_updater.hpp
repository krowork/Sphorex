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
    ~SceneUpdater() { drop_cloud_job(); }
    SceneUpdater(const SceneUpdater&) = delete;  // the clouds' thread reads scene_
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

    /// Tells how long (s) the last upload of the colours took: it counts as
    /// part of the cost of recolouring.
    void set_color_upload_cost(double seconds) { color_upload_cost_ = seconds; }

private:
    /// Waits for the clouds being worked out, if any, and drops them: they
    /// read the scene, so it must not be replaced before.
    void drop_cloud_job();

    /// Climate snapshot shown by the colours, in half snapshots (changes as
    /// the time runs; -1 without a climate).
    [[nodiscard]] long long climate_color_key(const SimClock& clock) const;

    /// Recolours the planet when the climate colours are out of date, at most
    /// ten times a second (a recolour rewrites every vertex colour). Returns
    /// whether it did.
    bool refresh_climate_colors(const SimClock& clock);

    /// Moves the clouds and their rain to the current time, at most fifteen times a second.
    /// Every column samples the clouds and their cells are rebuilt: another
    /// thread does it (cloud_job_) and a later frame shows the result.
    /// Returns whether there are new ones to show.
    bool refresh_clouds(const SimClock& clock, bool show_sky);

    /// Freezes and thaws the sea, rivers and lakes with the seasons, at most four
    /// times a second and when at least a day has passed. Returns whether any
    /// colour may have changed.
    bool refresh_water(const SimClock& clock);

    std::function<double()> now_;
    Scene scene_;
    std::future<std::optional<CloudUpdate>> cloud_job_;  ///< reads scene_

    double cloud_update_time_ = -10.0;
    double water_update_time_ = -10.0;
    double climate_recolor_time_ = -10.0;
    double climate_recolor_cost_ = 0.0;  ///< seconds the last recolouring took
    double color_upload_cost_ = 0.0;     ///< and its upload
    long long climate_key_ = -1;         ///< climate_color_key() of the colours shown
    long long storm_hour_ = 0;           ///< SimClock::storm_hour() of the moment shown
};

}  // namespace sphorex::viewer
