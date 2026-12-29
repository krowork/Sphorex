#include "scene/sound_synth.hpp"

#include "scene/step_recordings.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace sphorex::viewer {

namespace {

constexpr double kTau = 2.0 * std::numbers::pi;
/// Quieter than this, a sound is not made (some -80 dB).
constexpr double kSilent = 1e-4;
constexpr double kButterworth = 0.707;

/// How loud each is, all the way up, so that they stand well together.
constexpr double kWindGain = 0.55;
constexpr double kRainGain = 0.3;
constexpr double kRiverGain = 0.55;
constexpr double kCoastGain = 0.55;
constexpr double kSeaGain = 0.7;
constexpr double kStepGain = 0.55;

/// How a footing is made of recordings: one, and maybe another under it.
struct Layer {
    StepTake take = StepTake::Grass;
    double rate = 1.0;       ///< as fast as it was recorded: slower is heavier
    double level = 0.0;      ///< (0: none)
    double most_hz = 2e4;    ///< what is higher is dulled
};
/// By Footing. Water has none.
constexpr std::array<std::array<Layer, 2>, kFootingCount> kLayers{{
    {{{StepTake::Brush, 0.90, 0.60, 1'500.0}, {}}},                                         // Grass
    {{{StepTake::Brush, 1.10, 0.65, 2'000.0}, {}}},                                         // DryGrass
    {{{StepTake::Brush, 0.70, 0.70, 1'000.0}, {}}},                                         // Moss
    {{{StepTake::Brush, 0.80, 0.60, 1'300.0}, {}}},                                         // Tundra
    {{{StepTake::Rustle, 0.90, 0.45, 1'800.0}, {StepTake::Brush, 0.75, 0.35, 1'300.0}}},    // Litter
    {{{StepTake::Brush, 0.75, 0.60, 1'200.0}, {StepTake::Rustle, 0.72, 0.20, 1'300.0}}},    // WetLitter
    {{{StepTake::Brush, 0.78, 0.60, 1'400.0}, {}}},                                         // Needles
    {{{StepTake::Stone, 0.70, 0.75, 1'500.0}, {StepTake::Grass, 0.75, 0.35, 3'000.0}}},     // Earth
    {{{StepTake::Mud, 0.90, 0.45, 3'000.0}, {StepTake::Stone, 0.78, 0.60, 1'300.0}}},       // Clay
    {{{StepTake::Mud, 0.68, 1.00, 5'000.0}, {}}},                                           // Mud
    {{{StepTake::Grass, 0.82, 0.75, 5'000.0}, {}}},                                         // Sand
    {{{StepTake::Snow, 1.00, 1.00}, {}}},                                                   // Snow
    {{{StepTake::Stone, 1.00, 0.85, 1e4}, {}}},                                             // Stone
    {{{StepTake::Stone, 0.92, 0.60, 6'000.0}, {StepTake::Gravel, 1.05, 0.55, 9'000.0}}},    // Sandstone
    {{{StepTake::Stone, 1.18, 0.60}, {StepTake::Snow, 1.25, 0.35}}},                        // Ice
    {{{StepTake::Wood, 0.78, 0.60}, {StepTake::Snow, 1.10, 0.50}}},                         // SeaIce
    {{{StepTake::Wood, 1.00, 0.90}, {}}},                                                   // Wood
    {},                                                                                     // Water
}};
/// The signal of a cell taken away or put: notes, one after the other. They
/// are a machine's on purpose, to tell what was done from the planet's sounds.
struct Note {
    double after_s, hz;
    double bend_per_s;  ///< how its pitch moves
    double level, decay_s;
};
/// It falls ...
constexpr std::array<Note, 2> kTaken{{{0.0, 392.0, -5.0, 0.32, 0.040}, {0.060, 247.0, -5.0, 0.38, 0.060}}};
/// ... and it rises.
constexpr std::array<Note, 2> kPut{{{0.0, 262.0, 0.0, 0.36, 0.040}, {0.060, 392.0, 0.0, 0.32, 0.060}}};
/// Of many cells at once, it is this much lower.
constexpr double kManyPitch = 0.67;
constexpr double kTakeGain = 0.75;
/// All of them are dulled gently from here (Hz), and as slow as this at least:
/// close to the ear and bright they sound like a machine's.
constexpr double kSoftHz = 1'600.0;
constexpr double kSlowest = 0.85;
/// How loud the weight that lands is by them; less on what is hollow, whose
/// recordings have their own.
constexpr double kWeight = 0.9, kHollowWeight = 0.5;
/// What gives a step back: after how long (s), how loud, and up to where (Hz).
constexpr std::array<std::array<double, 2>, 3> kEchoes{{{0.011, 0.22}, {0.023, 0.15}, {0.037, 0.10}}};
constexpr double kEchoHz = 2'500.0;

/// How a footing sounds without recordings: noise in two bands, part of it smooth and part in
/// crumbs that break one by one, over the dull thump of the weight.
struct FootSound {
    double hz;         ///< the middle of its lower band
    double q;
    double bright_hz;  ///< and of its upper one
    double bright;     ///< how loud that is by the lower
    double rise_s;     ///< until it is at its loudest
    double decay_s;
    double level;
    double crumbs;     ///< the share of it in crumbs, 0 … 1
    double crumbs_s;   ///< how many a second, pressed the hardest
    double thump_hz;   ///< of the weight that lands
    double thump;
};
/// By Footing.
constexpr std::array<FootSound, kFootingCount> kFootSounds{{
    {900.0, 0.5, 3'600.0, 0.80, 0.022, 0.050, 0.62, 0.45, 1'500.0, 75.0, 0.55},   // Grass: a swish
    {1'500.0, 0.6, 5'000.0, 1.10, 0.016, 0.055, 0.62, 0.80, 1'600.0, 76.0, 0.45},  // DryGrass: straw that snaps
    {480.0, 0.5, 1'700.0, 0.25, 0.030, 0.060, 0.80, 0.15, 500.0, 60.0, 0.50},      // Moss: a cushion
    {620.0, 0.5, 2'900.0, 0.70, 0.020, 0.055, 0.85, 0.65, 500.0, 66.0, 0.55},      // Tundra: moss and dry twigs
    {1'300.0, 0.6, 4'200.0, 1.00, 0.010, 0.060, 0.85, 0.90, 700.0, 78.0, 0.50},   // Litter: dry leaves
    {520.0, 0.6, 1'800.0, 0.50, 0.018, 0.080, 1.05, 0.55, 350.0, 68.0, 0.55},      // WetLitter: soft and heavy
    {1'000.0, 0.6, 3'300.0, 0.55, 0.018, 0.045, 0.70, 0.75, 2'600.0, 66.0, 0.55},  // Needles: fine and springy
    {420.0, 0.5, 1'900.0, 0.40, 0.006, 0.040, 1.20, 0.50, 900.0, 80.0, 0.85},     // Earth
    {300.0, 0.7, 1'300.0, 0.30, 0.004, 0.030, 1.70, 0.25, 500.0, 92.0, 0.95},      // Clay: hard and dull
    {260.0, 0.8, 900.0, 0.35, 0.030, 0.110, 1.70, 0.30, 200.0, 58.0, 0.55},        // Mud: it sucks
    {800.0, 0.5, 3'000.0, 0.60, 0.026, 0.065, 0.60, 0.60, 3'500.0, 62.0, 0.45},   // Sand: it gives way
    {750.0, 0.7, 2'400.0, 0.70, 0.024, 0.085, 0.95, 0.90, 1'300.0, 58.0, 0.45},   // Snow: a crunch
    {1'100.0, 0.7, 3'200.0, 0.55, 0.002, 0.016, 1.60, 0.40, 900.0, 105.0, 0.75},  // Stone: a knock, some grit
    {850.0, 0.6, 3'800.0, 0.85, 0.004, 0.034, 1.05, 0.75, 2'400.0, 95.0, 0.65},    // Sandstone: loose grains on it
    {1'500.0, 1.0, 4'500.0, 0.70, 0.002, 0.018, 1.20, 0.55, 600.0, 115.0, 0.55},  // Ice
    {800.0, 1.6, 3'000.0, 0.50, 0.003, 0.050, 1.30, 0.60, 450.0, 88.0, 0.75},      // SeaIce: hollow, over water
    {330.0, 1.4, 1'400.0, 0.35, 0.002, 0.038, 2.10, 0.15, 500.0, 135.0, 0.90},    // Wood: hollow
    {700.0, 0.5, 2'600.0, 0.60, 0.022, 0.140, 0.80, 0.35, 700.0, 85.0, 0.35},     // Water: a splash
}};
constexpr double kFootS = 1.0;     ///< a footfall is over after this
constexpr double kThumpS = 0.022;  ///< the thump dies away in this …
constexpr double kDropS = 0.012;   ///< … and its pitch drops in this, as a blow's does

/// The gains of the two ears for a sound from a side: as loud in all.
std::array<float, 2> ears(double pan) {
    const double angle = 0.25 * std::numbers::pi * (1.0 + std::clamp(pan, -1.0, 1.0));
    return {static_cast<float>(std::numbers::sqrt2 * std::cos(angle)),
            static_cast<float>(std::numbers::sqrt2 * std::sin(angle))};
}

double smooth(double x) {
    x = std::clamp(x, 0.0, 1.0);
    return x * x * (3.0 - 2.0 * x);
}

/// Any of some recordings but the last one heard.
const StepRecordings::Take& another(const std::vector<StepRecordings::Take>& takes, std::size_t& last, Random& random) {
    std::size_t next = 0;
    if (takes.size() > 1) {
        last = std::min(last, takes.size() - 1);
        next = (last + 1 + static_cast<std::size_t>(random.below(takes.size() - 1))) % takes.size();
    }
    last = next;
    return takes[next];
}

/// Keeps a sample within [-1, 1], bending only the loud ones.
float limit(float x) {
    constexpr float kKnee = 0.7f;
    const float a = std::abs(x);
    if (a <= kKnee) return x;
    const float over = (a - kKnee) / (1.0f - kKnee);
    return std::copysign(kKnee + (1.0f - kKnee) * std::tanh(over), x);
}

}  // namespace

void SoundFilter::set(double hz, double q, double rate) {
    const double g = std::tan(std::numbers::pi * std::clamp(hz, 5.0, 0.45 * rate) / rate);
    const double k = 1.0 / q;
    const double a1 = 1.0 / (1.0 + g * (g + k));
    k_ = static_cast<float>(k);
    a1_ = static_cast<float>(a1);
    a2_ = static_cast<float>(g * a1);
    a3_ = static_cast<float>(g * g * a1);
}

float SoundSynth::Noise::white() noexcept {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(static_cast<std::int32_t>(state)) * 0x1.0p-31f;
}

/// Paul Kellet's filter, the short one.
float SoundSynth::Noise::next_pink() noexcept {
    const float w = white();
    pink[0] = 0.99765f * pink[0] + w * 0.0990460f;
    pink[1] = 0.96300f * pink[1] + w * 0.2965164f;
    pink[2] = 0.57000f * pink[2] + w * 1.0526913f;
    return 0.25f * (pink[0] + pink[1] + pink[2] + w * 0.1848f);
}

double SoundSynth::Wander::next(Random& random, double hz, double seconds) {
    at += hz * seconds;
    while (at >= 1.0) {
        at -= 1.0;
        from = to;
        to = random.unit();
    }
    return from + (to - from) * smooth(at);
}

SoundSynth::SoundSynth(std::uint64_t seed, double rate) : rate_(rate), random_(seed) {
    for (Noise& n : noise_) n.state = static_cast<std::uint32_t>(random_.bits()) | 1u;
    for (std::size_t e = 0; e < 2; ++e) {
        wind_deep_[e].set(110.0, kButterworth, rate_);
        rain_low_[e].set(900.0, kButterworth, rate_);
        rain_high_[e].set(7'500.0, kButterworth, rate_);
        surf_low_[e].set(160.0, kButterworth, rate_);
        surf_mid_[e].set(650.0, 0.5, rate_);
        surf_high_[e].set(2'600.0, kButterworth, rate_);
        sea_low_[e].set(230.0, kButterworth, rate_);
        echo_dull_[e].set(kEchoHz, kButterworth, rate_);
    }
    echo_.resize(static_cast<std::size_t>(kEchoes.back()[0] * rate_) + 2);
    soft_ = static_cast<float>(1.0 - std::exp(-kTau * kSoftHz / rate_));
    // The waves do not come all at once.
    for (std::size_t i = 0; i < waves_.size(); ++i) {
        new_wave(waves_[i]);
        waves_[i].t = waves_[i].period * static_cast<double>(i) / static_cast<double>(waves_.size());
    }
}

int SoundSynth::come(double per_second, double seconds) {
    const double mean = per_second * seconds;
    const auto whole = static_cast<int>(mean);
    return whole + (random_.unit() < mean - whole ? 1 : 0);
}

void SoundSynth::new_wave(Wave& wave) {
    wave = {.t = 0.0,
            .period = random_.uniform(9.0, 14.0),
            .breaks = random_.uniform(2.8, 4.2),
            .size = random_.uniform(0.55, 1.0),
            .pan = random_.uniform(-0.6, 0.6)};
}

void SoundSynth::ease(double seconds) {
    const double share = 1.0 - std::exp(-seconds / kEaseS);
    const auto to = [&](double SoundMix::*part, double least, double most) {
        const double asked = std::isfinite(asked_.*part) ? std::clamp(asked_.*part, least, most) : 0.0;
        mix_.*part += (asked - mix_.*part) * share;
    };
    for (double SoundMix::*part : {&SoundMix::wind, &SoundMix::rain, &SoundMix::river, &SoundMix::river_rush,
                                   &SoundMix::coast, &SoundMix::sea, &SoundMix::muffled}) {
        to(part, 0.0, 1.0);
    }
    to(&SoundMix::river_pan, -1.0, 1.0);
    to(&SoundMix::coast_pan, -1.0, 1.0);
    for (double SoundVolumes::*of : {&SoundVolumes::wind, &SoundVolumes::rain, &SoundVolumes::river,
                                     &SoundVolumes::coast, &SoundVolumes::sea, &SoundVolumes::steps,
                                     &SoundVolumes::edits}) {
        const double asked = asked_.volume.*of;
        const double most = std::isfinite(asked) ? std::clamp(asked, 0.0, kMostVolume) : 1.0;
        mix_.volume.*of += (most - mix_.volume.*of) * share;
    }
}

void SoundSynth::blip(double hz, double bend_per_s, double level, double decay_s, double pan) {
    Blip& b = blips_[next_blip_];
    next_blip_ = (next_blip_ + 1) % blips_.size();
    b.phase = 0.0f;
    b.turn = static_cast<float>(kTau * hz / rate_);
    b.bend = static_cast<float>(std::exp(bend_per_s / rate_));
    b.level = static_cast<float>(level);
    b.decay = static_cast<float>(std::exp(-1.0 / (decay_s * rate_)));
    b.gain = ears(pan);
}

void SoundSynth::set_recordings(std::shared_ptr<const StepRecordings> recordings) {
    if (recordings && !recordings->complete()) recordings.reset();
    recordings_ = std::move(recordings);
    playing_.fill({});
}

void SoundSynth::start(const std::vector<float>& samples, double turn, double level, double most_hz, double pan) {
    Playing& p = playing_[next_playing_];
    next_playing_ = (next_playing_ + 1) % playing_.size();
    p = Playing{};
    p.samples = &samples;
    p.turn = turn;
    p.gain = ears(pan);
    for (float& g : p.gain) g *= static_cast<float>(level);
    p.dull.set(most_hz, kButterworth, rate_);
}

void SoundSynth::start(StepTake take, double rate, double level, double most_hz, double pan) {
    const StepRecordings::Take& next = another(recordings_->of(take), last_take_[static_cast<std::size_t>(take)], random_);
    start(next.samples, rate * next.rate / rate_, level, most_hz, pan);
}

void SoundSynth::start_weight(double rate, double level, double pan) {
    const StepRecordings::Take& next = another(recordings_->weights(), last_take_.back(), random_);
    start(next.samples, rate * next.rate / rate_, level, 2e4, pan);
}

bool SoundSynth::play_step(Footing footing, double strength, double pan, double gain) {
    const std::array<Layer, 2>& layers = kLayers[static_cast<std::size_t>(footing)];
    if (!recordings_ || !(layers[0].level > 0.0)) return false;
    const double loud = kTakeGain * gain * strength;
    // The two of a step vary as one.
    const double pitch = random_.uniform(kSlowest, 1.0);
    for (const Layer& layer : layers) {
        if (!(layer.level > 0.0)) continue;
        // A light foot is duller.
        start(layer.take, layer.rate * pitch * random_.uniform(0.97, 1.03), loud * layer.level,
              layer.most_hz * (0.6 + 0.6 * strength), pan);
    }
    const bool hollow = footing == Footing::Wood || footing == Footing::SeaIce;
    start_weight(random_.uniform(0.92, 1.08), loud * layers[0].level * (hollow ? kHollowWeight : kWeight), pan);
    return true;
}

void SoundSynth::recorded(std::span<Pair> out) {
    if (!recordings_) return;
    std::array<Pair, kBlock> steps{};
    for (Playing& p : playing_) {
        if (p.samples == nullptr) continue;
        const std::vector<float>& x = *p.samples;
        for (std::size_t n = 0; n < out.size(); ++n) {
            const auto i = static_cast<std::size_t>(p.at);
            if (i + 1 >= x.size()) {
                p.samples = nullptr;
                break;
            }
            // Between two samples, along the curve through the four around.
            const auto f = static_cast<float>(p.at - static_cast<double>(i));
            const float b = x[i], c = x[i + 1];
            const float a = i > 0 ? x[i - 1] : b, d = i + 2 < x.size() ? x[i + 2] : c;
            const float y = b + 0.5f * f * (c - a + f * (2.0f * a - 5.0f * b + 4.0f * c - d + f * (3.0f * (b - c) + d - a)));
            p.soft += soft_ * (p.dull.next(y).low - p.soft);
            steps[n][0] += p.soft * p.gain[0];
            steps[n][1] += p.soft * p.gain[1];
            p.at += p.turn;
        }
    }
    for (std::size_t n = 0; n < out.size(); ++n) {
        for (std::size_t e = 0; e < 2; ++e) {
            float heard = steps[n][e];
            for (const auto& [after, level] : kEchoes) {
                const auto back = static_cast<std::size_t>(after * rate_);
                heard += static_cast<float>(level) * echo_[(echo_at_ + echo_.size() - back) % echo_.size()][e];
            }
            out[n][e] += heard;
            echo_[echo_at_][e] = echo_dull_[e].next(steps[n][e]).low;
        }
        echo_at_ = (echo_at_ + 1) % echo_.size();
    }
}

void SoundSynth::step(const Footfall& foot) {
    // As it is asked now: a step is over before a volume has eased in.
    const double volume = std::isfinite(asked_.volume.steps) ? std::clamp(asked_.volume.steps, 0.0, kMostVolume) : 1.0;
    if (play_step(foot.footing, std::clamp(foot.strength, 0.0, 1.0), foot.pan, volume)) return;
    Foot& f = feet_[next_foot_];
    next_foot_ = (next_foot_ + 1) % feet_.size();
    f = Foot{};
    f.footing = foot.footing;
    f.strength = std::clamp(foot.strength, 0.0, 1.0);
    // No two steps are alike; the harder, the sooner the toe follows.
    f.pitch = random_.uniform(0.78, 1.25);
    f.toe_s = random_.uniform(0.075, 0.125) * (1.15 - 0.5 * f.strength);
    f.toe = random_.uniform(0.35, 0.85);
    f.roll = random_.uniform(0.08, 0.28);
    f.decay = random_.uniform(0.75, 1.35);
    f.gain = ears(foot.pan);
    for (float& g : f.gain) g *= static_cast<float>(volume);
    const FootSound& s = kFootSounds[static_cast<std::size_t>(f.footing)];
    f.body.set(s.hz * f.pitch, s.q, rate_);
    f.bright.set(s.bright_hz * random_.uniform(0.8, 1.25), 0.6, rate_);
    f.weight.set(2.2 * s.thump_hz * f.pitch, kButterworth, rate_);
    if (f.footing == Footing::Mud) {
        // The air that comes in as the foot leaves it.
        for (int i = 0; i < 3; ++i) {
            blip(random_.uniform(130.0, 320.0), random_.uniform(5.0, 14.0), 0.07 * volume * f.strength * random_.unit(),
                 random_.uniform(0.02, 0.05), foot.pan);
        }
    }
    if (f.footing != Footing::Water) return;
    for (int i = 0; i < 6; ++i) {
        blip(random_.uniform(350.0, 1'100.0), random_.uniform(4.0, 12.0), 0.10 * volume * f.strength * random_.unit(),
             random_.uniform(0.02, 0.06), foot.pan + random_.uniform(-0.3, 0.3));
    }
}

void SoundSynth::edit(const CellSound& cell) {
    if (cell.blast_kg > 0.0) {
        go_off(cell.blast_kg, cell.away_m);
        return;
    }
    const double volume = std::isfinite(asked_.volume.edits) ? std::clamp(asked_.volume.edits, 0.0, kMostVolume) : 1.0;
    const double pitch = cell.many ? kManyPitch : 1.0;
    for (const Note& note : cell.put ? kPut : kTaken) {
        Cue& c = cues_[next_cue_];
        next_cue_ = (next_cue_ + 1) % cues_.size();
        c = {.wait = note.after_s, .hz = note.hz * pitch, .bend = note.bend_per_s, .level = volume * note.level,
             .decay_s = note.decay_s};
    }
}

void SoundSynth::go_off(double kg, double away_m) {
    constexpr double kSoundMS = 340.0;
    const double volume = std::isfinite(asked_.volume.edits) ? std::clamp(asked_.volume.edits, 0.0, kMostVolume) : 1.0;
    const double size = std::cbrt(kg), away = std::max(0.0, away_m);
    Boom& b = booms_[next_boom_];
    next_boom_ = (next_boom_ + 1) % booms_.size();
    b = Boom{};
    b.wait = away / kSoundMS;
    b.level = volume * std::min(1.6, 5.0 * size / (size * 3.0 + away));
    b.lasts_s = 0.25 + 0.06 * size;
    b.far = std::clamp(away / 150.0, 0.0, 1.0);
}

void SoundSynth::booms(std::span<Pair> out) {
    const double dt = 1.0 / rate_;
    for (Boom& b : booms_) {
        if (b.level <= 0.0) continue;
        // Bright as it comes, and duller and duller.
        const double hz = 90.0 + (4'000.0 * (1.0 - b.far) + 500.0) * std::exp(-b.t / 0.07);
        for (SoundFilter& low : b.low) low.set(hz, kButterworth, rate_);
        for (Pair& p : out) {
            if (b.wait > 0.0) {
                b.wait -= dt;
                continue;
            }
            const double loud = b.level * std::min(b.t / 0.002, 1.0) * std::exp(-b.t / b.lasts_s);
            const auto deep = static_cast<float>(0.7 * loud * std::sin(b.phase));
            for (std::size_t e = 0; e < 2; ++e) {
                p[e] += deep + static_cast<float>(1.5 * loud) * b.low[e].next(noise_[e].white()).low;
            }
            b.phase += kTau * (34.0 + 50.0 * std::exp(-b.t / 0.1)) * dt;
            b.t += dt;
        }
        if (b.t > 12.0 * b.lasts_s) b.level = 0.0;
    }
}

/// The notes of the edits: a tone with a little of its octave.
void SoundSynth::cues(std::span<Pair> out) {
    constexpr double kRiseS = 0.003;
    const double dt = 1.0 / rate_;
    for (Cue& c : cues_) {
        if (c.level <= 0.0) continue;
        for (Pair& p : out) {
            if (c.wait > 0.0) {
                c.wait -= dt;
                continue;
            }
            const double loud = c.level * std::min(c.t / kRiseS, 1.0) * std::exp(-c.t / c.decay_s);
            const auto x = static_cast<float>(loud * (std::sin(c.phase) + 0.1 * std::sin(2.0 * c.phase)));
            p[0] += x;
            p[1] += x;
            c.phase += kTau * c.hz * std::exp(c.bend * c.t) * dt;
            c.t += dt;
        }
        if (c.t > 12.0 * c.decay_s) c.level = 0.0;
    }
}

/// The air through whatever stands in it: a wide band that rises and swells
/// with the gusts, a rumble under it and, when it is strong, a whistle.
void SoundSynth::wind(std::span<Pair> out) {
    const double seconds = static_cast<double>(out.size()) / rate_;
    const double gust = gust_.next(random_, 0.22, seconds);
    const double flutter = flutter_.next(random_, 1.3, seconds);
    if (mix_.wind < kSilent) return;
    const double w = mix_.wind;
    const double blow = 0.7 * gust + 0.3 * flutter;
    const double level = kWindGain * mix_.volume.wind * w * (0.35 + 0.9 * blow);
    for (std::size_t e = 0; e < 2; ++e) {
        // Each ear hears its own eddies.
        const double side = e == 0 ? 1.0 : 1.08;
        wind_body_[e].set(side * (170.0 + 330.0 * w + 420.0 * w * blow), 0.8, rate_);
        wind_whistle_[e].set(side * (480.0 + 620.0 * gust + 90.0 * flutter), 9.0, rate_);
        const auto body = static_cast<float>(1.0 * level);
        const auto deep = static_cast<float>(0.45 * level * w);
        const auto whistle = static_cast<float>(1.1 * level * w * gust);
        for (Pair& p : out) {
            const float n = noise_[e].next_pink();
            p[e] += body * wind_body_[e].next(n).band + deep * wind_deep_[e].next(n).low +
                    whistle * wind_whistle_[e].next(n).band;
        }
    }
}

/// The hiss of all the drops together, and those that fall near, one by one.
void SoundSynth::rain(std::span<Pair> out) {
    if (mix_.rain < kSilent) return;
    const double r = mix_.rain;
    const double gain = kRainGain * mix_.volume.rain;
    const auto hiss = static_cast<float>(gain * r * (0.25 + 0.75 * r));
    for (std::size_t e = 0; e < 2; ++e) {
        for (Pair& p : out) {
            const float over = rain_low_[e].next(noise_[e].white()).high;
            p[e] += hiss * rain_high_[e].next(over).low;
        }
    }
    const double seconds = static_cast<double>(out.size()) / rate_;
    for (int i = come(25.0 + 260.0 * r, seconds); i > 0; --i) {
        const double near = random_.unit();
        blip(random_.uniform(1'400.0, 5'200.0), random_.uniform(-30.0, 10.0),
             gain * (0.25 + 0.75 * r) * 0.32 * near * near * near, random_.uniform(0.002, 0.007),
             random_.uniform(-1.0, 1.0));
    }
}

/// Water over stones: noise in three bands whose loudness wanders, and the
/// bubbles, whose pitch rises as they come up. A brook is mostly bubbles, a
/// torrent mostly noise.
void SoundSynth::river(std::span<Pair> out) {
    const double seconds = static_cast<double>(out.size()) / rate_;
    const double eddy = eddy_.next(random_, 2.2, seconds);
    if (mix_.river < kSilent) return;
    const double rush = mix_.river_rush;
    const double level = kRiverGain * mix_.volume.river * mix_.river;
    const Pair side = ears(0.7 * mix_.river_pan);
    for (std::size_t e = 0; e < 2; ++e) {
        const double lean = e == 0 ? eddy : 1.0 - eddy;
        river_low_[e].set(230.0 + 60.0 * rush, 0.7, rate_);
        river_mid_[e].set(620.0 + 260.0 * lean + 200.0 * rush, 0.8, rate_);
        river_high_[e].set(1'900.0 + 700.0 * rush, 0.6, rate_);
        const auto low = static_cast<float>(level * side[e] * (0.25 + 0.25 * rush));
        const auto mid = static_cast<float>(level * side[e] * (0.35 + 0.35 * lean + 0.15 * rush));
        const auto high = static_cast<float>(level * side[e] * (0.22 + 0.3 * rush));
        for (Pair& p : out) {
            const float n = noise_[e].next_pink();
            p[e] += low * river_low_[e].next(n).band + mid * river_mid_[e].next(n).band +
                    high * river_high_[e].next(n).band;
        }
    }
    for (int i = come(70.0 - 25.0 * rush, seconds); i > 0; --i) {
        const double big = random_.unit();
        blip(1'500.0 - 1'150.0 * std::sqrt(big), random_.uniform(3.0, 14.0),
             level * 0.13 * (1.0 - 0.5 * rush) * random_.unit(), 0.012 + 0.045 * big,
             0.7 * mix_.river_pan + random_.uniform(-0.4, 0.4));
    }
}

/// The surf: each wave swells, breaks, and hisses as it runs back.
void SoundSynth::coast(std::span<Pair> out) {
    const double seconds = static_cast<double>(out.size()) / rate_;
    std::array<double, 2> low{}, mid{}, high{};
    for (Wave& w : waves_) {
        w.t += seconds;
        if (w.t >= w.period) new_wave(w);
        const double after = w.t - w.breaks;
        const double ends = std::clamp(w.period - w.t, 0.0, 1.0);
        const double comes = std::pow(std::clamp(w.t / w.breaks, 0.0, 1.0), 3.0);
        const double rolls = after < 0.0 ? comes : std::exp(-after / 1.0);
        const double breaks = after < 0.0 ? 0.12 * comes + 0.88 * smooth(1.0 + after / 0.45) : std::exp(-after / 1.3);
        const double hisses = after < 0.0 ? 0.0 : (1.0 - std::exp(-after / 0.4)) * std::exp(-after / 2.4);
        const std::array<float, 2> side = ears(0.6 * mix_.coast_pan + 0.6 * w.pan);
        for (std::size_t e = 0; e < 2; ++e) {
            const double s = w.size * ends * side[e];
            low[e] += s * rolls;
            mid[e] += s * breaks;
            high[e] += s * hisses;
        }
    }
    if (mix_.coast < kSilent) return;
    const double level = kCoastGain * mix_.volume.coast * mix_.coast;
    for (std::size_t e = 0; e < 2; ++e) {
        const auto l = static_cast<float>(level * 1.1 * low[e]);
        const auto m = static_cast<float>(level * 1.1 * mid[e]);
        const auto h = static_cast<float>(level * 0.55 * high[e]);
        for (Pair& p : out) {
            const float n = noise_[e].next_pink();
            p[e] += l * surf_low_[e].next(n).low + m * surf_mid_[e].next(n).band + h * surf_high_[e].next(n).high;
        }
    }
}

/// The open sea: a deep swell that comes and goes, and water that slops.
void SoundSynth::sea(std::span<Pair> out) {
    const double seconds = static_cast<double>(out.size()) / rate_;
    const double swell = swell_.next(random_, 0.28, seconds);
    const double slosh = slosh_.next(random_, 0.75, seconds);
    if (mix_.sea < kSilent) return;
    const double level = kSeaGain * mix_.volume.sea * mix_.sea;
    for (std::size_t e = 0; e < 2; ++e) {
        const double lean = e == 0 ? slosh : 1.0 - slosh;
        sea_mid_[e].set(330.0 + 380.0 * lean, 0.9, rate_);
        const auto deep = static_cast<float>(level * (0.15 + 0.25 * swell));
        const auto slops = static_cast<float>(level * (0.15 + 1.0 * lean * lean * (0.4 + 0.6 * swell)));
        for (Pair& p : out) {
            const float n = noise_[e].next_pink();
            p[e] += deep * sea_low_[e].next(n).low + slops * sea_mid_[e].next(n).band;
        }
    }
}

void SoundSynth::feet(std::span<Pair> out) {
    const double dt = 1.0 / rate_;
    for (Foot& f : feet_) {
        if (f.strength <= 0.0) continue;
        const FootSound& s = kFootSounds[static_cast<std::size_t>(f.footing)];
        const double decay = s.decay_s * f.decay;
        const auto press = [&](double t, double slower) {
            if (t < 0.0) return 0.0;
            return t < s.rise_s ? smooth(t / s.rise_s) : std::exp(-(t - s.rise_s) / (decay * slower));
        };
        // A light foot is duller.
        const double bright = s.bright * (0.25 + 0.6 * f.strength);
        for (Pair& p : out) {
            const double roll = f.t < f.toe_s ? smooth(f.t / f.toe_s) : std::exp(-(f.t - f.toe_s) / decay);
            const double pressed = press(f.t, 1.0) + f.roll * roll + f.toe * press(f.t - f.toe_s, 1.4);
            // Crumbs break as the foot presses, each as loud and as bright as
            // it happens to be; most are small.
            const float draw = 0.5f * (noise_[1].white() + 1.0f);
            if (draw < static_cast<float>(s.crumbs_s * std::min(pressed, 1.0) * dt)) {
                const double size = random_.unit();
                f.grain = static_cast<float>(0.5 + 1.9 * size * size * size);
                f.grain_decay = static_cast<float>(std::exp(-dt / random_.uniform(0.0004, 0.0035)));
                f.grain_bright = static_cast<float>(random_.uniform(0.2, 1.8));
            }
            const float n = noise_[0].white();
            const auto even = static_cast<float>(1.0 - s.crumbs);
            const float crumb = static_cast<float>(1.6 * s.crumbs) * f.grain;
            f.grain *= f.grain_decay;
            const double low = static_cast<double>(f.body.next(n * (even + crumb)).band);
            const double high = static_cast<double>(f.bright.next(n * (even + crumb * f.grain_bright)).band);
            // The weight: mostly a dull blow, with little of a tone.
            const double blow = (f.t < 0.003 ? f.t / 0.003 : std::exp(-(f.t - 0.003) / kThumpS)) +
                                0.35 * f.toe * press(f.t - f.toe_s, 0.5);
            const double dull = 3.0 * static_cast<double>(f.weight.next(n).low) +
                                0.45 * std::sin(static_cast<double>(f.thump_phase));
            f.thump_phase += static_cast<float>(kTau * s.thump_hz * f.pitch * (1.0 + 0.9 * std::exp(-f.t / kDropS)) * dt);
            const double sound = s.level * pressed * (low + bright * high) + s.thump * blow * dull;
            const auto x = static_cast<float>(kStepGain * f.strength * sound);
            p[0] += x * f.gain[0];
            p[1] += x * f.gain[1];
            f.t += dt;
        }
        if (f.t > kFootS) f.strength = 0.0;
    }
}

void SoundSynth::blips(std::span<Pair> out) {
    for (Blip& b : blips_) {
        if (b.level < 1e-5f) continue;
        for (Pair& p : out) {
            const float x = b.level * std::sin(b.phase);
            p[0] += x * b.gain[0];
            p[1] += x * b.gain[1];
            b.phase += b.turn;
            b.turn = std::min(b.turn * b.bend, 2.5f);
            b.level *= b.decay;
        }
        b.phase = std::fmod(b.phase, static_cast<float>(kTau));
    }
}

void SoundSynth::render(std::span<float> stereo) {
    for (std::size_t i = 0; i + 1 < stereo.size(); i += 2) {
        if (used_ == kBlock) {
            used_ = 0;
            block_.fill(Pair{});
            const std::span<Pair> out(block_);
            ease(static_cast<double>(kBlock) / rate_);
            wind(out);
            rain(out);
            river(out);
            coast(out);
            sea(out);
            feet(out);
            recorded(out);
            blips(out);
            booms(out);
            // What is between takes the high sounds first.
            const double open = 1.0 - mix_.muffled;
            const auto level = static_cast<float>(0.45 + 0.55 * open);
            for (std::size_t e = 0; e < 2; ++e) {
                dull_[e].set(280.0 * std::pow(20'000.0 / 280.0, open), kButterworth, rate_);
                for (Pair& p : out) p[e] = level * dull_[e].next(p[e]).low;
            }
            // Not of the planet: nothing dulls them.
            cues(out);
            for (Pair& p : out) {
                for (float& x : p) x = limit(x);
            }
        }
        stereo[i] = block_[used_][0];
        stereo[i + 1] = block_[used_][1];
        ++used_;
    }
}

}  // namespace sphorex::viewer
