// Sphorex Viewer — owns the scene and keeps it up to date as the time runs: the
// climate colours, the ice on the water and the clouds, each at its own pace.
// Free of any windowing dependency, like scene.hpp: it tells what has changed,
// for the renderer to upload. A new scene is built on another thread while the
// one before is still shown, and kept up to date, until it is done.
#pragma once

#include "clock.hpp"
#include "scene.hpp"
#include "scene_layers.hpp"

#include <any>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace sphorex::viewer {

/// What refresh() has changed of the scene.
struct SceneChanges {
    bool colors = false;  ///< Scene::colors
    bool clouds = false;  ///< Scene::cloud_layer, with its rain
};

/// How far the scene being built has gone.
struct RebuildProgress {
    double fraction = 0.0;  ///< from 0 to 1
    const char* stage = "";  ///< see Progress::stage()
};

/// A scene that request() asked for, now done: shown, or not applied.
struct Rebuilt {
    /// Why it could not be built (empty if it was): the scene is still the one before.
    std::string error;
    /// What the Prepare of the updater gave for it (empty without one, or after an error).
    std::any prepared;
    /// It shows another planet than the scene before (another seed), or the
    /// one before had none.
    bool other_planet = false;

    [[nodiscard]] bool ok() const { return error.empty(); }
};

class SceneUpdater {
public:
    /// Works out on the thread that builds a scene what the renderer needs of
    /// it to show it (SceneRenderer::prepare), for Rebuilt::prepared.
    using Prepare = std::function<std::any(const Scene&)>;

    /// `now`: the real time, in seconds from any origin.
    explicit SceneUpdater(std::function<double()> now, Prepare prepare = {})
        : now_(std::move(now)), prepare_(std::move(prepare)) {}
    ~SceneUpdater();
    SceneUpdater(const SceneUpdater&) = delete;  // the jobs read scene_
    SceneUpdater& operator=(const SceneUpdater&) = delete;

    [[nodiscard]] const Scene& scene() const { return scene_; }

    /// Builds the scene of these settings at the clock's time, reusing what it
    /// can of the one before, and waits for it. Throws as build_scene(), and
    /// the scene is then still the one before. Drops any request() under way.
    void rebuild(const ViewSettings& settings, const SimClock& clock);

    /// Begins to build the scene of these settings at the clock's time on
    /// another thread, reusing what it can of the one shown; poll() shows it
    /// once it is done. A request under way is cancelled, and this one
    /// begins as soon as it stops.
    void request(const ViewSettings& settings, const SimClock& clock);
    /// What request() is building, if anything, and how far it has gone.
    [[nodiscard]] std::optional<RebuildProgress> rebuilding() const;
    /// The settings of the scene being built (or waiting to be), if any.
    [[nodiscard]] const ViewSettings* requested() const;
    /// To be called every frame, before refresh(): once the scene asked for
    /// is done, and nothing works out anything on the scene shown, makes it
    /// the scene and returns it (or why it could not be built).
    std::optional<Rebuilt> poll();
    /// Waits for the scene asked for and makes it the scene (none was: an error).
    Rebuilt wait();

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
    /// whether there are new ones to show. `hold`: begins none (see holding()).
    bool refresh_colors(const SimClock& clock, bool hold);
    /// A built scene waits to be shown: nothing new is begun on the scene,
    /// to take its place as soon as the jobs under way are done.
    [[nodiscard]] bool holding() const;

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
    /// `hold`: begins none (see holding()).
    bool refresh_clouds(const SimClock& clock, bool show_sky, bool hold);

    /// Begins to freeze and thaw the sea, rivers and lakes with the seasons, at
    /// most four times a second and when at least a day has passed. Returns
    /// whether it did.
    bool begin_water(const SimClock& clock);

    /// A scene being built on another thread.
    struct Build {
        ViewSettings settings;
        SimClock clock;  ///< whose time it shows
        std::shared_ptr<Progress> progress;
        struct Result {
            Scene scene;
            std::any prepared;
        };
        std::future<Result> job;
    };
    /// Begins to build the scene of these settings (as rebuild()).
    [[nodiscard]] Build begin_build(const ViewSettings& settings, const SimClock& clock) const;
    /// Makes a built scene the scene, at the time it was built for.
    void adopt(Build::Result result, const SimClock& clock);
    /// Frees what is no longer needed on another thread: a large scene takes long.
    void retire(std::shared_ptr<void> gone);

    std::function<double()> now_;
    Prepare prepare_;
    Scene scene_;
    std::optional<Build> build_;     ///< under way (or done, not yet shown)
    std::optional<Build> next_;      ///< asked for since: its job is not begun yet
    std::future<void> retiring_;     ///< frees what retire() was given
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
