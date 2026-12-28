#include "scene/sound_synth.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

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

/// How a footing sounds: noise through a band, cut into grains, over a thump.
struct FootSound {
    double hz;        ///< the middle of its band
    double q;
    double rise_s;    ///< until it is at its loudest
    double decay_s;
    double level;
    double grains;    ///< a second: litter and snow crackle (0: smooth)
    double thump_hz;  ///< of the weight that lands
    double thump;
};
/// By Footing.
constexpr std::array<FootSound, kFootingCount> kFootSounds{{
    {2600.0, 0.6, 0.018, 0.055, 0.75, 0.0, 72.0, 0.40},      // Grass: a swish
    {3200.0, 0.7, 0.008, 0.075, 1.10, 900.0, 78.0, 0.40},    // Litter: dry leaves
    {900.0, 0.6, 0.006, 0.045, 1.00, 0.0, 82.0, 0.60},       // Earth
    {1500.0, 0.5, 0.025, 0.085, 0.85, 0.0, 62.0, 0.30},      // Sand: it gives way
    {1250.0, 0.9, 0.020, 0.110, 1.60, 1400.0, 58.0, 0.30},   // Snow: a crunch
    {2100.0, 1.2, 0.001, 0.018, 1.60, 0.0, 125.0, 0.50},     // Stone: a knock
    {3400.0, 2.0, 0.001, 0.022, 1.60, 0.0, 150.0, 0.35},     // Ice
    {420.0, 2.5, 0.001, 0.045, 2.20, 0.0, 170.0, 0.70},      // Wood: hollow
    {1100.0, 0.5, 0.020, 0.160, 1.10, 0.0, 90.0, 0.25},      // Water: a splash
}};
constexpr double kToeS = 0.085;  ///< the toe comes down this long after the heel
constexpr double kToe = 0.55;    ///< this loud
constexpr double kFootS = 0.9;   ///< a footfall is over after this
constexpr double kThumpS = 0.035;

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
    }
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
                                     &SoundVolumes::coast, &SoundVolumes::sea, &SoundVolumes::steps}) {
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

void SoundSynth::step(const Footfall& foot) {
    Foot& f = feet_[next_foot_];
    next_foot_ = (next_foot_ + 1) % feet_.size();
    f = Foot{};
    f.footing = foot.footing;
    f.strength = std::clamp(foot.strength, 0.0, 1.0);
    // No two steps are alike.
    f.pitch = random_.uniform(0.85, 1.18);
    f.gain = ears(foot.pan);
    // As it is asked now: a step is over before a volume has eased in.
    const double volume = std::isfinite(asked_.volume.steps) ? std::clamp(asked_.volume.steps, 0.0, kMostVolume) : 1.0;
    for (float& g : f.gain) g *= static_cast<float>(volume);
    const FootSound& s = kFootSounds[static_cast<std::size_t>(f.footing)];
    f.filter.set(s.hz * f.pitch, s.q, rate_);
    if (f.footing != Footing::Water) return;
    for (int i = 0; i < 6; ++i) {
        blip(random_.uniform(350.0, 1'100.0), random_.uniform(4.0, 12.0), 0.10 * volume * f.strength * random_.unit(),
             random_.uniform(0.02, 0.06), foot.pan + random_.uniform(-0.3, 0.3));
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
        const auto press = [&](double t) {
            if (t < 0.0) return 0.0;
            return t < s.rise_s ? t / s.rise_s : std::exp(-(t - s.rise_s) / s.decay_s);
        };
        const double turn = kTau * s.thump_hz * f.pitch * dt;
        for (Pair& p : out) {
            float n = noise_[0].white();
            if (s.grains > 0.0) {
                // Between two grains it dies away.
                if (0.5f * (noise_[1].white() + 1.0f) < static_cast<float>(s.grains * dt)) f.grain = 1.0f;
                n *= 1.6f * f.grain;
                f.grain *= 0.994f;
            }
            const double heel = press(f.t) + kToe * press(f.t - kToeS);
            const double weight = f.t < 0.004 ? f.t / 0.004 : std::exp(-(f.t - 0.004) / kThumpS);
            const double sound = s.level * heel * static_cast<double>(f.filter.next(n).band) +
                                 s.thump * weight * std::sin(static_cast<double>(f.thump_phase));
            f.thump_phase += static_cast<float>(turn);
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
            blips(out);
            // What is between takes the high sounds first.
            const double open = 1.0 - mix_.muffled;
            const auto level = static_cast<float>(0.45 + 0.55 * open);
            for (std::size_t e = 0; e < 2; ++e) {
                dull_[e].set(280.0 * std::pow(20'000.0 / 280.0, open), kButterworth, rate_);
                for (Pair& p : out) p[e] = limit(level * dull_[e].next(p[e]).low);
            }
        }
        stereo[i] = block_[used_][0];
        stereo[i + 1] = block_[used_][1];
        ++used_;
    }
}

}  // namespace sphorex::viewer
