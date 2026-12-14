#include "scene_updater.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace sphorex::viewer {

namespace {

/// Shortest time (seconds) between two states of the clouds.
constexpr double kCloudInterval = 1.0 / 15.0;
/// Simulated time (days) between two states of the clouds when the time goes
/// slowly: ten minutes, in which they hardly move.
constexpr double kCloudStepDays = 10.0 / 1440.0;
/// Longest time (seconds) between two states, however slow the time.
constexpr double kLongestCloudInterval = 2.0;

/// Time (seconds) between two states of the clouds at the clock's speed: each
/// one fades into the next over all of it.
double cloud_interval(const SimClock& clock) {
    const double days_per_second = TimeSpeed::days_per_second(clock.speed());
    if (days_per_second <= 0.0) return kCloudInterval;
    return std::clamp(kCloudStepDays / days_per_second, kCloudInterval, kLongestCloudInterval);
}
/// A fade lasts this many times what the clouds take to work out, for the
/// next ones to be ready when it ends.
constexpr double kFadeMargin = 1.2;
/// Shortest fade (seconds): some frames longer than kCloudInterval, so that
/// the next clouds are begun as soon as it does.
constexpr double kShortestFade = 0.1;

}  // namespace

void SceneUpdater::rebuild(const ViewSettings& settings, const SimClock& clock) {
    drop_jobs();
    Scene scene = build_scene(settings, &scene_);
    scene_ = std::move(scene);
    recolor_climate(scene_, clock.days(), clock.storm_days());
    climate_key_ = climate_color_key(clock);
    storm_hour_ = clock.storm_hour();
    update_water(scene_, clock.days());
    water_update_time_ = now_();
    update_clouds(scene_, clock.days(), clock.weather_days());
    cloud_update_time_ = now_();
    fade_begin_ = fade_end_ = cloud_update_time_;
    cloud_seconds_ = 0.0;  // another grid may take much less
}

double SceneUpdater::cloud_fade() const {
    const double now = now_();
    return now >= fade_end_ ? 1.0 : std::clamp((now - fade_begin_) / (fade_end_ - fade_begin_), 0.0, 1.0);
}

SceneChanges SceneUpdater::refresh(const SimClock& clock, bool show_sky) {
    let_go();
    SceneChanges changes;
    changes.colors = refresh_colors(clock);
    changes.clouds = refresh_clouds(clock, show_sky);
    return changes;
}

void SceneUpdater::drop_jobs() {
    if (cloud_job_.valid()) cloud_job_.wait();
    if (color_job_.valid()) {
        color_job_.wait();
        climate_key_ = -2;  // none: should the scene stay, its colours are still due
    }
    cloud_job_ = {};
    cloud_ready_time_.reset();
    color_job_ = {};
    if (letting_go_.valid()) letting_go_.wait();
    replaced_.reset();
}

void SceneUpdater::let_go() {
    if (!replaced_) return;
    if (letting_go_.valid()) letting_go_.wait();  // long done: one every few frames at most
    letting_go_ = std::async(std::launch::async, [replaced = std::move(*replaced_)]() mutable {
        const CloudUpdate gone = std::move(replaced);
    });
    replaced_.reset();
}

bool SceneUpdater::refresh_clouds(const SimClock& clock, bool show_sky) {
    bool changed = false;
    const CloudLayer& layer = scene_.cloud_layer;
    if (cloud_job_.valid()) {
        if (cloud_job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        if (!cloud_ready_time_) {
            cloud_ready_time_ = now_();
            // It grows at once and shrinks little by little: were a fade too
            // short, the clouds would stop at its end.
            const double seconds = *cloud_ready_time_ - cloud_update_time_;
            cloud_seconds_ = std::max(seconds, 0.9 * cloud_seconds_ + 0.1 * seconds);
        }
        if (show_sky && now_() < fade_end_) return false;
        if (std::optional<CloudUpdate> update = cloud_job_.get()) {
            const bool fades = !std::isnan(layer.t_days);
            replaced_ = apply_clouds(scene_, std::move(*update));
            changed = true;
            // From the end of the last one, which was between two frames.
            fade_begin_ = std::max(fade_end_, *cloud_ready_time_);
            const double fade = std::max({kShortestFade, kFadeMargin * cloud_seconds_, cloud_interval(clock)});
            fade_end_ = fade_begin_ + (fades ? fade : 0.0);
        }
        cloud_ready_time_.reset();
    }
    if (!show_sky) {
        // They are not kept up to date: leave none of another time.
        if (!std::isnan(layer.t_days)) clear_clouds(scene_);
        return changed;
    }
    if (layer.t_days == clock.days() && layer.weather_days == clock.weather_days()) return changed;
    if (now_() - cloud_update_time_ < cloud_interval(clock)) return changed;
    cloud_update_time_ = now_();
    cloud_job_ = std::async(std::launch::async, [&scene = std::as_const(scene_), clock] {
        return compute_clouds(scene, clock.days(), clock.weather_days(), true);
    });
    return changed;
}

bool SceneUpdater::refresh_colors(const SimClock& clock) {
    bool changed = false;
    if (color_job_.valid()) {
        if (color_job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        if (std::optional<ColorUpdate> update = color_job_.get()) {
            changed = !update->colors.empty();
            apply_colors(scene_, std::move(*update));
        }
    }
    // The water first: the climate, due more often, would leave it no turn.
    if (!begin_water(clock)) begin_climate_colors(clock);
    return changed;
}

bool SceneUpdater::begin_water(const SimClock& clock) {
    if (!scene_.planet_cells) return false;
    if (std::abs(scene_.water_time_days - clock.days()) < 1.0) return false;
    if (now_() - water_update_time_ < 0.25) return false;
    water_update_time_ = now_();
    color_job_ = std::async(std::launch::async, [&scene = std::as_const(scene_), t_days = clock.days()] {
        return compute_water(scene, t_days);
    });
    return true;
}

long long SceneUpdater::climate_color_key(const SimClock& clock) const {
    if (!scene_.climate) return -1;
    const climate::ClimateMap& z = scene_.climate.map();
    return static_cast<long long>(std::floor(clock.days() / z.year_days() * 2.0 * z.samples_per_year()));
}

void SceneUpdater::begin_climate_colors(const SimClock& clock) {
    const long long key = climate_color_key(clock);
    const long long hour = clock.storm_hour();
    if (key < 0 || (key == climate_key_ && hour == storm_hour_)) return;
    if (now_() - climate_recolor_time_ < 0.1) return;
    const bool same_climate = key == climate_key_;
    climate_key_ = key;
    storm_hour_ = hour;
    climate_recolor_time_ = now_();
    const ColorMode mode = scene_.settings.color_mode;
    // Else only the cell panel shows it.
    const bool recolor = is_climate_color(mode) && (!same_climate || is_weather_color(mode));
    color_job_ = std::async(std::launch::async, [&scene = std::as_const(scene_), clock, recolor] {
        return recolor ? compute_climate_colors(scene, clock.days(), clock.storm_days())
                       : compute_moment(scene, clock.days(), clock.storm_days());
    });
}

}  // namespace sphorex::viewer
