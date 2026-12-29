// Sphorex Viewer — all that is heard over a deep planet: the sounds of what is
// around the eye, of its steps and of its edits, and the music of the season.
#pragma once

#include "app/audio_device.hpp"
#include "app/music.hpp"
#include "app/sounds.hpp"
#include "scene/calendar.hpp"
#include "scene/deep_clouds.hpp"
#include "scene/deep_controls.hpp"
#include "scene/deep_eye.hpp"
#include "scene/deep_world.hpp"
#include "scene/roof_over.hpp"
#include "scene/soundscape.hpp"
#include "scene/theme.hpp"

#include <optional>

namespace sphorex::viewer {

/// What is listened to in a frame.
struct SoundScene {
    const DeepWorld& world;
    const DeepClouds* sky = nullptr;  ///< null: without clouds
    const DeepEye& eye;
    const DeepWalker& walker;
    const Theme& theme;
    RoofOver& roof;
};

class DeepSound {
public:
    /// Opens the audio device; without one, or without the files of the
    /// music, it goes on without them, and says so.
    DeepSound();

    /// Lets a frame of `dt` seconds pass, with the sounds of the planet `on`
    /// or silent, and the cell taken away or put in it, if one was.
    void hear(const SoundScene& scene, bool on, const std::optional<CellSound>& edited, double dt);
    /// Lets a frame of `dt` seconds pass with the music of a season, or with
    /// none.
    void play(std::optional<Season> season, double dt);
    /// The waters around are others: another ground, or the sea froze or thawed.
    void forget_waters() { water_around_.forget(); }

private:
    SoundMix mix_around(const SoundScene& scene);

    /// The device first: what plays on it goes before it.
    AudioDevice device_;
    std::optional<PlanetSounds> sounds_;  ///< null without a device
    std::optional<SeasonMusic> music_;    ///< null without its files
    WaterAround water_around_;
    Footsteps footsteps_;
};

}  // namespace sphorex::viewer
