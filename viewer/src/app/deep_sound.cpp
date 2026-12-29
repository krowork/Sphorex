// All that is heard over a deep planet: see deep_sound.hpp.
#include "app/deep_sound.hpp"

#include "app/assets.hpp"

#include <cstdint>
#include <cstdio>

namespace sphorex::viewer {

namespace {

/// Vivaldi's Four Seasons, one folder or file for each (see music.hpp).
constexpr const char* kMusic = "music";
/// The recordings of the steps (scene/step_recordings.hpp).
constexpr const char* kSteps = "steps";

}  // namespace

DeepSound::DeepSound() {
    if (device_.ready()) sounds_.emplace(device_, asset_path(kSteps));
    music_.emplace(asset_path(kMusic), device_);
    if (!music_->any()) {
        std::fprintf(stderr, "no music of the seasons in %s (viewer/assets/fetch_music.sh downloads it)\n",
                     asset_path(kMusic).c_str());
        music_.reset();
    }
}

void DeepSound::hear(const SoundScene& scene, bool on, const std::optional<CellSound>& edited, double dt) {
    if (!sounds_) return;
    if (!on) {
        sounds_->update({}, std::nullopt, std::nullopt);
        return;
    }
    std::optional<Footfall> foot;
    if (scene.eye.from_above()) {
        footsteps_ = {};
    } else {
        foot = footsteps_.step(scene.world, scene.eye.camera, scene.walker, scene.theme, dt);
    }
    sounds_->update(mix_around(scene), foot, edited);
}

void DeepSound::play(std::optional<Season> season, double dt) {
    if (music_) music_->update(season, dt);
}

SoundMix DeepSound::mix_around(const SoundScene& scene) {
    const DeepWorld& world = scene.world;
    const Vec3& eye = scene.eye.camera.eye;
    water_around_.look(world, eye);
    Surroundings around;
    around.over_ground_m = world.height_over_ground(eye);
    around.over_sea_m = eye.length() - world.terrain().sea_radius();
    around.under_water = world.in_water(eye);
    around.right = scene.eye.camera.frame().right;
    around.river = water_around_.river(eye);
    around.coast = water_around_.coast(eye);
    around.sea = water_around_.sea(eye);
    if (scene.sky && scene.sky->map()) {
        const WeatherPoint weather = scene.sky->weather_at(eye);
        around.wind_m_s = weather.wind.length();
        if (scene.sky->column_at(eye).at(around.over_sea_m) == static_cast<std::uint8_t>(SkyContents::Rain)) {
            around.rain_mm_day = weather.rain_mm_day;
            around.roofed = scene.roof.over(world, eye);
        }
    }
    SoundMix mix = sound_mix(around);
    mix.volume = scene.theme.sounds;
    return mix;
}

}  // namespace sphorex::viewer
