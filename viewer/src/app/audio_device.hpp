// Sphorex Viewer — the audio device, open while this lives: the music and the
// sounds (music.hpp, sounds.hpp) play on it, and go before it.
#pragma once

#include <raylib.h>

#include <cstdio>

namespace sphorex::viewer {

class AudioDevice {
public:
    AudioDevice() {
        InitAudioDevice();
        ready_ = IsAudioDeviceReady();
        if (!ready_) std::fprintf(stderr, "no audio device: the planet is silent\n");
    }
    ~AudioDevice() {
        if (ready_) CloseAudioDevice();
    }
    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;

    [[nodiscard]] bool ready() const noexcept { return ready_; }

private:
    bool ready_ = false;
};

}  // namespace sphorex::viewer
