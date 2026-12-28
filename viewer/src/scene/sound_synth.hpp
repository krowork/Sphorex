// Sphorex Viewer — the sounds of the planet, made sample by sample: the wind,
// the rain, the rivers, the surf of the coasts, the open sea and the steps of
// who walks. There are no recordings: each is noise through filters that move
// as the thing itself does, and short tones for drops and bubbles. Pure C++,
// so that it is tested without an audio device; app/sounds.hpp plays it, and
// soundscape.hpp says what is heard where.
#pragma once

#include "sphorex/random.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace sphorex::viewer {

/// How much louder or softer than the viewer has it each sound is (1: as it
/// has it; 0: not heard), as a theme asks (theme.hpp).
struct SoundVolumes {
    double wind = 1.0;
    double rain = 1.0;
    double river = 1.0;
    double coast = 1.0;
    double sea = 1.0;
    double steps = 1.0;
};
/// The most of them.
inline constexpr double kMostVolume = 2.0;

/// How loud each sound is (0 … 1), and from which side it comes (-1 left …
/// 1 right).
struct SoundMix {
    double wind = 0.0;
    double rain = 0.0;
    double river = 0.0;
    double river_pan = 0.0;
    double river_rush = 0.0;  ///< how fast it runs: 0 a brook that babbles, 1 a torrent that roars
    double coast = 0.0;
    double coast_pan = 0.0;
    double sea = 0.0;
    /// How much what is between dulls it all, the steps too: 0 nothing, 1
    /// under water.
    double muffled = 0.0;
    SoundVolumes volume{};
};

/// What a foot treads on, by how it sounds.
enum class Footing : std::uint8_t { Grass, Litter, Earth, Sand, Snow, Stone, Ice, Wood, Water };
inline constexpr std::size_t kFootingCount = 9;

/// A foot that comes down.
struct Footfall {
    Footing footing = Footing::Earth;
    double strength = 0.5;  ///< 0 … 1
    double pan = 0.0;       ///< the left foot a little to the left
};

/// A filter that gives the low and the band parts of what goes in (state
/// variable, trapezoidal: stable however its frequency moves).
class SoundFilter {
public:
    /// `q`: how narrow its band is, whose peak stays at 1.
    void set(double hz, double q, double rate);
    struct Out {
        float low;
        float band;
        float high;
    };
    Out next(float in) noexcept {
        const float v3 = in - s2_;
        const float v1 = a1_ * s1_ + a2_ * v3;
        const float v2 = s2_ + a2_ * s1_ + a3_ * v3;
        s1_ = 2.0f * v1 - s1_;
        s2_ = 2.0f * v2 - s2_;
        return {v2, k_ * v1, in - k_ * v1 - v2};
    }

private:
    float k_ = 1.0f, a1_ = 1.0f, a2_ = 0.0f, a3_ = 0.0f;
    float s1_ = 0.0f, s2_ = 0.0f;
};

class SoundSynth {
public:
    explicit SoundSynth(std::uint64_t seed = 1, double rate = 48'000.0);

    /// The mix to go to: it eases to it in about kEaseS, so that nothing
    /// starts or stops at once.
    void set(const SoundMix& mix) noexcept { asked_ = mix; }
    static constexpr double kEaseS = 0.5;
    /// A foot comes down now.
    void step(const Footfall& foot);
    /// The next samples, in pairs (left, right), each within [-1, 1].
    void render(std::span<float> stereo);

private:
    static constexpr std::size_t kBlock = 64;  ///< frames between two moves of the filters
    using Pair = std::array<float, 2>;

    /// White noise in [-1, 1), and pink: as loud in each octave.
    struct Noise {
        std::uint32_t state = 1;
        std::array<float, 3> pink{};
        float white() noexcept;
        float next_pink() noexcept;
    };
    /// A value that wanders within [0, 1], smoothly.
    struct Wander {
        double from = 0.5, to = 0.5, at = 0.0;
        double next(Random& random, double hz, double seconds);
    };
    /// A drop or a bubble: a tone that dies away, its pitch rising or falling.
    struct Blip {
        float phase = 0.0f, turn = 0.0f, bend = 1.0f;
        float level = 0.0f, decay = 0.0f;
        Pair gain{};
    };
    /// A wave that comes in, breaks and runs back.
    struct Wave {
        double t = 0.0, period = 10.0, breaks = 4.0, size = 1.0, pan = 0.0;
    };
    /// A footfall that sounds: its heel, and its toe a little later.
    struct Foot {
        Footing footing = Footing::Earth;
        double t = 0.0;
        double strength = 0.0;  ///< 0: over
        double pitch = 1.0;
        float grain = 0.0f;
        float thump_phase = 0.0f;
        Pair gain{};
        SoundFilter filter;
    };

    void ease(double seconds);
    void blip(double hz, double bend_per_s, double level, double decay_s, double pan);
    void wind(std::span<Pair> out);
    void rain(std::span<Pair> out);
    void river(std::span<Pair> out);
    void coast(std::span<Pair> out);
    void sea(std::span<Pair> out);
    void feet(std::span<Pair> out);
    void blips(std::span<Pair> out);
    void new_wave(Wave& wave);
    /// How many of something that comes `per_second` times come in a block.
    int come(double per_second, double seconds);

    double rate_;
    Random random_;
    SoundMix asked_;
    SoundMix mix_;  ///< as it is heard now
    std::array<Noise, 2> noise_;
    Wander gust_, flutter_, eddy_, swell_, slosh_;
    std::array<SoundFilter, 2> wind_body_, wind_whistle_, wind_deep_;
    std::array<SoundFilter, 2> rain_low_, rain_high_;
    std::array<SoundFilter, 2> river_low_, river_mid_, river_high_;
    std::array<SoundFilter, 2> surf_low_, surf_mid_, surf_high_;
    std::array<SoundFilter, 2> sea_low_, sea_mid_;
    std::array<SoundFilter, 2> dull_;
    std::array<Wave, 3> waves_;
    std::array<Blip, 64> blips_;
    std::size_t next_blip_ = 0;
    std::array<Foot, 4> feet_;
    std::size_t next_foot_ = 0;
    std::array<Pair, kBlock> block_{};
    std::size_t used_ = kBlock;  ///< of block_, given already
};

}  // namespace sphorex::viewer
