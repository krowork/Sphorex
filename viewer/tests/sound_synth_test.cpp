// Tests of the sounds of the planet, sample by sample (no audio device).
#include "scene/sound_synth.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr std::size_t kRate = 48'000;

std::vector<float> play(SoundSynth& synth, double seconds) {
    std::vector<float> out(2 * static_cast<std::size_t>(seconds * kRate));
    synth.render(out);
    return out;
}

/// How loud: the root of the mean square of an ear's samples, or of both.
double loudness(const std::vector<float>& samples, int ear = -1) {
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (ear >= 0 && static_cast<int>(i % 2) != ear) continue;
        sum += static_cast<double>(samples[i]) * samples[i];
        ++count;
    }
    return std::sqrt(sum / static_cast<double>(std::max<std::size_t>(count, 1)));
}

bool within_bounds(const std::vector<float>& samples) {
    return std::ranges::all_of(samples, [](float x) { return std::isfinite(x) && std::abs(x) <= 1.0f; });
}

/// How loud a mix is once it has eased in, over the time of some waves.
double loudness_of(const SoundMix& mix) {
    SoundSynth synth(3, kRate);
    synth.set(mix);
    (void)play(synth, 4.0);
    const std::vector<float> samples = play(synth, 24.0);
    CHECK(within_bounds(samples));
    return loudness(samples);
}

}  // namespace

TEST_CASE(sound_synth_is_silent_until_asked) {
    SoundSynth synth(1, kRate);
    CHECK(loudness(play(synth, 1.0)) == 0.0);
}

TEST_CASE(sound_synth_each_sound_is_heard_and_none_drowns_the_rest) {
    for (double SoundMix::*part : {&SoundMix::wind, &SoundMix::rain, &SoundMix::river, &SoundMix::coast, &SoundMix::sea}) {
        SoundMix mix;
        mix.*part = 1.0;
        mix.river_rush = 1.0;
        const double loud = loudness_of(mix);
        CHECK(loud > 0.03 && loud < 0.25);
        mix.*part = 0.3;
        CHECK(loudness_of(mix) < 0.6 * loud);
    }
}

TEST_CASE(sound_synth_all_at_once_stays_within_bounds) {
    SoundSynth synth(5, kRate);
    synth.set({.wind = 1.0, .rain = 1.0, .river = 1.0, .river_rush = 1.0, .coast = 1.0, .sea = 1.0});
    for (int i = 0; i < 20; ++i) {
        synth.step({.footing = static_cast<Footing>(static_cast<std::size_t>(i) % kFootingCount), .strength = 1.0});
        CHECK(within_bounds(play(synth, 0.3)));
    }
    // What is not a number is not heard.
    synth.set({.wind = std::nan("")});
    CHECK(within_bounds(play(synth, 1.0)));
}

TEST_CASE(sound_synth_eases_in_and_out) {
    SoundSynth synth(1, kRate);
    synth.set({.rain = 1.0});
    const double first = loudness(play(synth, 0.05));
    (void)play(synth, 4.0);
    const double full = loudness(play(synth, 1.0));
    CHECK(first < 0.2 * full);
    synth.set({});
    (void)play(synth, 10.0);
    CHECK(loudness(play(synth, 1.0)) < 1e-4);
}

TEST_CASE(sound_synth_pans_and_muffles) {
    SoundSynth right(1, kRate);
    right.set({.river = 1.0, .river_pan = 1.0});
    (void)play(right, 4.0);
    const std::vector<float> samples = play(right, 4.0);
    CHECK(loudness(samples, 1) > 2.0 * loudness(samples, 0));

    const SoundMix clear{.rain = 1.0};
    const SoundMix dull{.rain = 1.0, .muffled = 1.0};
    CHECK(loudness_of(dull) < 0.3 * loudness_of(clear));
}

TEST_CASE(sound_synth_a_step_sounds_and_dies_away) {
    for (std::size_t i = 0; i < kFootingCount; ++i) {
        SoundSynth synth(7, kRate);
        synth.step({.footing = static_cast<Footing>(i), .strength = 0.6});
        CHECK(loudness(play(synth, 0.2)) > 0.01);
        (void)play(synth, 1.0);
        CHECK(loudness(play(synth, 0.5)) < 1e-4);
    }
}

TEST_CASE(sound_synth_is_the_same_whatever_the_buffers) {
    const SoundMix mix{.wind = 0.5, .river = 0.5, .coast = 0.7};
    SoundSynth whole(9, kRate), parts(9, kRate);
    whole.set(mix);
    parts.set(mix);
    const std::vector<float> a = play(whole, 0.5);
    std::vector<float> b(a.size());
    for (std::size_t at = 0; at < b.size();) {
        const std::size_t n = std::min<std::size_t>(2 * 37, b.size() - at);
        parts.render(std::span(b).subspan(at, n));
        at += n;
    }
    CHECK(a == b);
}

TEST_CASE(sound_synth_volumes_of_a_theme) {
    // Louder past the loudest of the planet's own, and none at 0.
    const double loud = loudness_of({.river = 1.0});
    CHECK_NEAR(loudness_of({.river = 1.0, .volume = {.river = 1.5}}) / loud, 1.5, 0.1);
    CHECK(loudness_of({.river = 1.0, .volume = {.river = 0.0}}) < 1e-3 * loud);
    CHECK_NEAR(loudness_of({.river = 1.0, .volume = {.wind = 0.0}}) / loud, 1.0, 1e-6);
    // A step has its own at once.
    SoundSynth synth(1, kRate);
    synth.set({.volume = {.steps = 0.0}});
    synth.step({.footing = Footing::Water, .strength = 1.0});
    CHECK(loudness(play(synth, 0.5)) == 0.0);
}
