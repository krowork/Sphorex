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

/// A crackle is what stands out, over some kCrackleS, of how loud the footfall
/// is over some kSwishS around.
constexpr double kCrackleS = 0.0008, kSwishS = 0.022;
/// It goes down to this much of that.
constexpr float kLeftOfCrackle = 0.9f;

/// How loud `samples` are around each of them (the mean of their size), over
/// `seconds` to each side.
std::vector<float> loudness_around(const std::vector<float>& samples, double seconds, double rate) {
    const std::size_t half = std::max<std::size_t>(1, static_cast<std::size_t>(seconds * rate));
    std::vector<double> sums(samples.size() + 1, 0.0);
    for (std::size_t i = 0; i < samples.size(); ++i) sums[i + 1] = sums[i] + std::abs(static_cast<double>(samples[i]));
    std::vector<float> out(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const std::size_t from = i > half ? i - half : 0, to = std::min(samples.size(), i + half + 1);
        out[i] = static_cast<float>((sums[to] - sums[from]) / static_cast<double>(2 * half + 1));
    }
    return out;
}

/// Takes the crackles out of a footfall: what is left is the swish under them.
void take_crackles_out(std::vector<float>& samples, double rate) {
    // Twice: the first time they are part of what is around them.
    for (int pass = 0; pass < 2; ++pass) {
        const std::vector<float> now = loudness_around(samples, kCrackleS, rate);
        const std::vector<float> around = loudness_around(samples, kSwishS, rate);
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const float most = kLeftOfCrackle * around[i];
            if (now[i] > most) samples[i] *= most / now[i];
        }
    }
}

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
    if (of == StepTake::Grass || of == StepTake::Leaves) {
        std::vector<float> brush = samples;
        take_crackles_out(brush, rate);
        make_as_loud(brush, rate);
        const StepTake soft = of == StepTake::Grass ? StepTake::Brush : StepTake::Rustle;
        takes_[static_cast<std::size_t>(soft)].push_back({std::move(brush), rate});
    }
    make_as_loud(samples, rate);
    takes_[static_cast<std::size_t>(of)].push_back({std::move(samples), rate});
}

bool StepRecordings::complete() const {
    return std::ranges::none_of(takes_, [](const std::vector<Take>& takes) { return takes.empty(); });
}

}  // namespace sphorex::viewer
