#include "app/sounds.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <span>

namespace sphorex::viewer {

namespace {
constexpr unsigned kRate = 48'000;
}  // namespace

struct PlanetSounds::Player {
    std::mutex mutex;  ///< of what was asked: held for a copy only
    SoundMix mix;
    std::array<Footfall, 4> feet;
    std::size_t feet_count = 0;

    SoundSynth synth{1, kRate};  ///< the audio thread's alone

    static std::atomic<Player*> playing;

    static void fill(void* data, unsigned frames) {
        const std::span<float> out(static_cast<float*>(data), std::size_t{2} * frames);
        Player* player = playing.load();
        if (player == nullptr) {
            for (float& x : out) x = 0.0f;
            return;
        }
        // It never waits: what cannot be read now is read the next time.
        if (const std::unique_lock lock(player->mutex, std::try_to_lock); lock) {
            player->synth.set(player->mix);
            for (std::size_t i = 0; i < player->feet_count; ++i) player->synth.step(player->feet[i]);
            player->feet_count = 0;
        }
        player->synth.render(out);
    }
};

std::atomic<PlanetSounds::Player*> PlanetSounds::Player::playing{nullptr};

PlanetSounds::PlanetSounds(const AudioDevice& device) {
    if (!device.ready()) return;
    stream_ = LoadAudioStream(kRate, 32, 2);
    if (!IsAudioStreamValid(stream_)) return;
    player_ = std::make_unique<Player>();
    Player::playing = player_.get();
    SetAudioStreamCallback(stream_, &Player::fill);
    PlayAudioStream(stream_);
}

PlanetSounds::~PlanetSounds() {
    if (!player_) return;
    // Once unloaded, the audio thread does not call back again.
    UnloadAudioStream(stream_);
    Player::playing = nullptr;
}

void PlanetSounds::update(const SoundMix& mix, const std::optional<Footfall>& foot) {
    if (!player_) return;
    const std::scoped_lock lock(player_->mutex);
    player_->mix = mix;
    if (foot && player_->feet_count < player_->feet.size()) player_->feet[player_->feet_count++] = *foot;
}

}  // namespace sphorex::viewer
