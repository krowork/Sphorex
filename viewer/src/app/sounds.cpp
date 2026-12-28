#include "app/sounds.hpp"

#include "scene/step_recordings.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <span>
#include <vector>

namespace sphorex::viewer {

namespace {
constexpr unsigned kRate = 48'000;

/// The recordings in a folder: grass_1.ogg, grass_2.ogg... of each.
std::shared_ptr<const StepRecordings> read_steps(const std::string& folder) {
    auto out = std::make_shared<StepRecordings>();
    for (std::size_t k = 0; k < kStepTakes; ++k) {
        for (int n = 1;; ++n) {
            const std::string name = folder + "/" + std::string(kStepTakeNames[k]) + "_" + std::to_string(n);
            std::string file;
            for (const char* ext : {".ogg", ".wav"}) {
                std::error_code none;
                if (std::filesystem::is_regular_file(name + ext, none)) file = name + ext;
            }
            if (file.empty()) break;
            Wave wave = LoadWave(file.c_str());
            if (!IsWaveValid(wave)) {
                std::fprintf(stderr, "cannot read %s\n", file.c_str());
                continue;
            }
            WaveFormat(&wave, static_cast<int>(wave.sampleRate), 32, 1);
            const auto* samples = static_cast<const float*>(wave.data);
            out->add(static_cast<StepTake>(k), std::vector<float>(samples, samples + wave.frameCount), wave.sampleRate);
            UnloadWave(wave);
        }
    }
    if (!out->complete()) std::fprintf(stderr, "no recordings of every step in %s: they are synthesized\n", folder.c_str());
    return out;
}
}  // namespace

struct PlanetSounds::Player {
    std::mutex mutex;  ///< of what was asked: held for a copy only
    SoundMix mix;
    std::array<Footfall, 4> feet;
    std::size_t feet_count = 0;
    std::array<CellSound, 4> cells;
    std::size_t cells_count = 0;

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
            for (std::size_t i = 0; i < player->cells_count; ++i) player->synth.edit(player->cells[i]);
            player->cells_count = 0;
        }
        player->synth.render(out);
    }
};

std::atomic<PlanetSounds::Player*> PlanetSounds::Player::playing{nullptr};

PlanetSounds::PlanetSounds(const AudioDevice& device, const std::string& steps) {
    if (!device.ready()) return;
    stream_ = LoadAudioStream(kRate, 32, 2);
    if (!IsAudioStreamValid(stream_)) return;
    player_ = std::make_unique<Player>();
    player_->synth.set_recordings(read_steps(steps));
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

void PlanetSounds::update(const SoundMix& mix, const std::optional<Footfall>& foot,
                          const std::optional<CellSound>& cell) {
    if (!player_) return;
    const std::scoped_lock lock(player_->mutex);
    player_->mix = mix;
    if (foot && player_->feet_count < player_->feet.size()) player_->feet[player_->feet_count++] = *foot;
    if (cell && player_->cells_count < player_->cells.size()) player_->cells[player_->cells_count++] = *cell;
}

}  // namespace sphorex::viewer
