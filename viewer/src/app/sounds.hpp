// Sphorex Viewer — plays the sounds of the planet (scene/sound_synth.hpp) on
// the audio device, whose thread asks for them as it needs them.
#pragma once

#include "app/audio_device.hpp"
#include "scene/sound_synth.hpp"

#include <raylib.h>

#include <memory>
#include <optional>
#include <string>

namespace sphorex::viewer {

class PlanetSounds {
public:
    /// The device must outlive it; without one, it is silent. One at a time:
    /// raylib's callbacks do not say whose they are. `steps`: the folder of
    /// the recordings of the steps (scene/step_recordings.hpp); if some are
    /// missing, the steps are synthesized.
    PlanetSounds(const AudioDevice& device, const std::string& steps);
    ~PlanetSounds();
    PlanetSounds(const PlanetSounds&) = delete;
    PlanetSounds& operator=(const PlanetSounds&) = delete;

    /// What is heard from now on, a foot that came down and a cell
    /// taken away or put, if there were.
    void update(const SoundMix& mix, const std::optional<Footfall>& foot, const std::optional<CellSound>& cell);

private:
    struct Player;  ///< what the audio thread reads
    std::unique_ptr<Player> player_;
    AudioStream stream_{};
};

}  // namespace sphorex::viewer
