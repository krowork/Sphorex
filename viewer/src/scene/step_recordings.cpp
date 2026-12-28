#include "scene/step_recordings.hpp"

#include "scene/sound_synth.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sphorex::viewer {

namespace {
constexpr double kRumbleHz = 60.0;
/// It begins where it first is this share of its peak, less a moment (s).
constexpr float kBegins = 0.04f;
constexpr double kBeforeS = 0.004;
constexpr double kWindowS = 0.05;
constexpr double kFadeS = 0.05;
/// What is heard of the weight that lands.
constexpr double kWeightLeastHz = 45.0, kWeightMostHz = 170.0;

/// Makes a footfall as loud as StepRecordings::kLoudness, and fades it out.
void make_as_loud(std::vector<float>& samples, double rate) {
    const auto window = std::min(samples.size(), static_cast<std::size_t>(kWindowS * rate));
    double sum = 0.0, loudest = 0.0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        sum += static_cast<double>(samples[i]) * samples[i];
        if (i >= window) sum -= static_cast<double>(samples[i - window]) * samples[i - window];
        loudest = std::max(loudest, sum);
    }
    if (!(loudest > 0.0)) return;
    const auto gain = static_cast<float>(StepRecordings::kLoudness / std::sqrt(loudest / static_cast<double>(window)));
    const std::size_t fade = std::min(samples.size(), static_cast<std::size_t>(kFadeS * rate));
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const std::size_t left = samples.size() - 1 - i;
        samples[i] *= gain * (left < fade ? static_cast<float>(left) / static_cast<float>(fade) : 1.0f);
    }
}
}  // namespace

void StepRecordings::add(StepTake of, std::vector<float> samples, double rate) {
    SoundFilter rumble;
    rumble.set(kRumbleHz, 0.707, rate);
    float peak = 0.0f;
    for (float& x : samples) {
        x = rumble.next(std::isfinite(x) ? x : 0.0f).high;
        peak = std::max(peak, std::abs(x));
    }
    if (!(peak > 1e-4f)) return;
    const auto begins = std::ranges::find_if(samples, [&](float x) { return std::abs(x) >= kBegins * peak; });
    const auto before = static_cast<std::ptrdiff_t>(kBeforeS * rate);
    samples.erase(samples.begin(), begins - std::min(before, begins - samples.begin()));

    if (of == StepTake::Stone) {
        std::vector<float> weight = samples;
        SoundFilter over, under;
        over.set(kWeightLeastHz / kWeightRate, 0.707, rate);
        under.set(kWeightMostHz / kWeightRate, 0.707, rate);
        for (float& x : weight) x = under.next(over.next(x).high).low;
        make_as_loud(weight, rate * kWeightRate);
        weights_.push_back({std::move(weight), rate * kWeightRate});
    }
    make_as_loud(samples, rate);
    takes_[static_cast<std::size_t>(of)].push_back({std::move(samples), rate});
}

bool StepRecordings::complete() const {
    return std::ranges::none_of(takes_, [](const std::vector<Take>& takes) { return takes.empty(); });
}

}  // namespace sphorex::viewer
