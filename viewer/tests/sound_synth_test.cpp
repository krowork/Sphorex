// Tests of the sounds of the planet, sample by sample (no audio device).
#include "scene/sound_synth.hpp"
#include "scene/step_recordings.hpp"
#include "test_framework.hpp"

#include <raylib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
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

TEST_CASE(step_recordings_are_cut_and_made_as_loud) {
    StepRecordings steps;
    steps.add(StepTake::Mud, std::vector<float>(1000, 0.0f), 44'100.0);
    CHECK(steps.of(StepTake::Mud).empty());  // silent
    for (const float loud : {0.02f, 0.8f}) {
        std::vector<float> samples(20'000, 0.0f);
        for (std::size_t i = 8'000; i < 14'000; ++i) samples[i] = loud * std::sin(0.1f * static_cast<float>(i));
        steps.add(StepTake::Mud, samples, 44'100.0);
        const std::vector<float>& cut = steps.of(StepTake::Mud).back().samples;
        CHECK(cut.size() > 12'000 && cut.size() < 12'300 && cut.back() == 0.0f);
        CHECK_NEAR(loudness(std::vector<float>(cut.begin() + 1'000, cut.begin() + 4'000)), StepRecordings::kLoudness, 0.01);
    }
    CHECK(!steps.complete() && steps.weights().empty());
    // Of those on stone, their weight too.
    std::vector<float> blow(20'000);
    for (std::size_t i = 0; i < blow.size(); ++i) blow[i] = std::sin(0.03f * static_cast<float>(i));
    steps.add(StepTake::Stone, blow, 44'100.0);
    CHECK(steps.weights().size() == 1 && loudness(steps.weights()[0].samples) > 0.1);
}

TEST_CASE(sound_synth_steps_of_the_viewers_recordings) {
    auto steps = std::make_shared<StepRecordings>();
    for (std::size_t k = 0; k < kStepTakes; ++k) {
        for (int n = 1; n < 20; ++n) {
            const std::string name = std::string(SPHOREX_STEPS) + "/" + std::string(kStepTakeNames[k]) + "_" + std::to_string(n);
            for (const char* ext : {".ogg", ".wav"}) {
                if (!std::filesystem::exists(name + ext)) continue;
                Wave wave = LoadWave((name + ext).c_str());
                CHECK(IsWaveValid(wave));
                WaveFormat(&wave, static_cast<int>(wave.sampleRate), 32, 1);
                const auto* data = static_cast<const float*>(wave.data);
                steps->add(static_cast<StepTake>(k), std::vector<float>(data, data + wave.frameCount), wave.sampleRate);
                UnloadWave(wave);
            }
        }
    }
    CHECK(steps->complete());
    for (std::size_t i = 0; i < kFootingCount; ++i) {
        SoundSynth synth(7, kRate);
        synth.set_recordings(steps);
        const Footfall foot{.footing = static_cast<Footing>(i), .strength = 0.6};
        synth.step(foot);
        const std::vector<float> first = play(synth, 1.5);
        CHECK(within_bounds(first) && loudness(first) > 0.003);
        CHECK(loudness(play(synth, 0.2)) < 1e-4);
        synth.step(foot);
        CHECK(play(synth, 1.5) != first);  // no two alike
        synth.set({.volume = {.steps = 0.0}});
        synth.step(foot);
        CHECK(loudness(play(synth, 0.5)) == 0.0);
    }
    // Without some of each, they are synthesized.
    SoundSynth synth(7, kRate);
    synth.set_recordings(std::make_shared<StepRecordings>());
    synth.step({.footing = Footing::Snow});
    CHECK(loudness(play(synth, 0.3)) > 0.003);
}

TEST_CASE(sound_synth_cells_taken_and_put) {
    for (const bool put : {false, true}) {
        for (const bool many : {false, true}) {
            SoundSynth synth(7, kRate), under(7, kRate);
            synth.edit({.put = put, .many = many});
            const std::vector<float> heard = play(synth, 0.3);
            CHECK(within_bounds(heard) && loudness(heard) > 0.02);
            (void)play(synth, 1.0);
            CHECK(loudness(play(synth, 0.5)) == 0.0);
            // Under water it is heard as well.
            under.set({.muffled = 1.0});
            (void)play(under, 5.0);
            under.edit({.put = put, .many = many});
            CHECK_NEAR(loudness(play(under, 0.3)) / loudness(heard), 1.0, 0.01);
        }
    }
    SoundSynth taken(7, kRate), put(7, kRate);
    taken.edit({});
    put.edit({.put = true});
    CHECK(play(taken, 0.3) != play(put, 0.3));
    SoundSynth synth(7, kRate);
    synth.set({.volume = {.edits = 0.0}});
    synth.edit({.put = true});
    CHECK(loudness(play(synth, 0.5)) == 0.0);
}

TEST_CASE(sound_synth_booms_once_the_sound_gets_here) {
    SoundSynth near(7, kRate), far(7, kRate), none(7, kRate);
    near.edit({.blast_kg = 50.0, .away_m = 5.0});
    const std::vector<float> heard = play(near, 0.4);
    CHECK(within_bounds(heard) && loudness(heard) > 0.05);
    (void)play(near, 8.0);
    CHECK(loudness(play(near, 0.5)) == 0.0);
    // From 170 m, half a second later and softer.
    far.edit({.blast_kg = 50.0, .away_m = 170.0});
    CHECK(loudness(play(far, 0.45)) == 0.0);
    const double soft = loudness(play(far, 0.4));
    CHECK(soft > 0.0 && soft < 0.6 * loudness(heard));
    none.set({.volume = {.edits = 0.0}});
    none.edit({.blast_kg = 50.0});
    CHECK(loudness(play(none, 0.5)) == 0.0);
}

TEST_CASE(step_recordings_brush_has_no_crackles) {
    // A swish with a crackle in the middle: it goes, and the swish stays.
    StepRecordings steps;
    std::vector<float> samples(12'000);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = (i >= 6'000 && i < 6'050 ? 0.9f : 0.05f) * std::sin(0.4f * static_cast<float>(i));
    }
    steps.add(StepTake::Grass, samples, 44'100.0);
    const auto stands_out = [](const std::vector<float>& x) {
        const auto loudest = [&](std::size_t from, std::size_t to) {
            float most = 0.0f;
            for (std::size_t i = from; i < to; ++i) most = std::max(most, std::abs(x[i]));
            return most;
        };
        return loudest(5'500, 6'500) / loudest(2'000, 4'000);
    };
    CHECK(stands_out(steps.of(StepTake::Grass)[0].samples) > 10.0f);
    CHECK(stands_out(steps.of(StepTake::Brush)[0].samples) < 3.0f);
}
