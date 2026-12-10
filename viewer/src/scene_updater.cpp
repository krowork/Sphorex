#include "scene_updater.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace sphorex::viewer {

void SceneUpdater::rebuild(const ViewSettings& settings, const SimClock& clock) {
    drop_cloud_job();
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
    changes.colors = refresh_climate_colors(clock);
    changes.clouds = refresh_clouds(clock, show_sky);
    changes.colors |= refresh_water(clock);
    return changes;
}

void SceneUpdater::drop_cloud_job() {
    if (cloud_job_.valid()) cloud_job_.wait();
    cloud_job_ = {};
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

bool SceneUpdater::refresh_water(const SimClock& clock) {
    if (!scene_.planet_cells) return false;
    if (std::abs(scene_.water_time_days - clock.days()) < 1.0) return false;
    if (now_() - water_update_time_ < 0.25) return false;
    water_update_time_ = now_();
    return update_water(scene_, clock.days());
}

long long SceneUpdater::climate_color_key(const SimClock& clock) const {
    if (!scene_.climate) return -1;
    const climate::ClimateMap& z = *scene_.climate;
    return static_cast<long long>(std::floor(clock.days() / z.year_days() * 2.0 * z.samples_per_year()));
}

bool SceneUpdater::refresh_climate_colors(const SimClock& clock) {
    const long long key = climate_color_key(clock);
    const long long hour = clock.storm_hour();
    if (key < 0 || (key == climate_key_ && hour == storm_hour_)) return false;
    // At most a quarter of the time goes into it, however many the cells.
    const double start = now_();
    const double cost = climate_recolor_cost_ + color_upload_cost_;
    if (start - climate_recolor_time_ < std::max(0.1, 4.0 * cost)) return false;
    bool recolored = false;
    if (key == climate_key_ && !is_weather_color(scene_.settings.color_mode)) {
        set_moment(scene_, clock.days(), clock.storm_days());  // only the cell panel shows the storms
    } else {
        recolored = recolor_climate(scene_, clock.days(), clock.storm_days());
    }
    climate_key_ = key;
    storm_hour_ = hour;
    climate_recolor_time_ = start;
    climate_recolor_cost_ = now_() - start;
    return recolored;
}

}  // namespace sphorex::viewer
