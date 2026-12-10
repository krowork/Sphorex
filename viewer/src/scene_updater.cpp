#include "scene_updater.hpp"

#include <chrono>
#include <cmath>
#include <utility>

namespace sphorex::viewer {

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
}

SceneChanges SceneUpdater::refresh(const SimClock& clock, bool show_sky) {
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
    color_job_ = {};
}

bool SceneUpdater::refresh_clouds(const SimClock& clock, bool show_sky) {
    bool changed = false;
    if (cloud_job_.valid()) {
        if (cloud_job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        if (std::optional<CloudUpdate> update = cloud_job_.get()) {
            apply_clouds(scene_, std::move(*update));
            changed = true;
        }
    }
    const CloudLayer& layer = scene_.cloud_layer;
    if (!show_sky) {
        // They are not kept up to date: leave none of another time.
        if (!std::isnan(layer.t_days)) clear_clouds(scene_);
        return changed;
    }
    if (layer.t_days == clock.days() && layer.weather_days == clock.weather_days()) return changed;
    if (now_() - cloud_update_time_ < 1.0 / 15.0) return changed;
    cloud_update_time_ = now_();
    cloud_job_ = std::async(std::launch::async, [&scene = std::as_const(scene_), clock] {
        return compute_clouds(scene, clock.days(), clock.weather_days());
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
    const climate::ClimateMap& z = *scene_.climate;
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
