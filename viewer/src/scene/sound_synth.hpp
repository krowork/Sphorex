// Sphorex Viewer — the sounds of the planet, made sample by sample: the wind,
// the rain, the rivers, the surf of the coasts, the open sea and the steps of
// who walks. Each is noise through filters that move as the thing itself
// does, and short tones for drops and bubbles; but the steps, which the ear
// knows too well for that, are recordings if it is given them
// (step_recordings.hpp), all but those in water. The cells taken away and
// put give a signal of two notes. Pure C++,
// so that it is tested without an audio device; app/sounds.hpp plays it, and
// soundscape.hpp says what is heard where.
#pragma once

#include "sphorex/random.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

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
    double edits = 1.0;  ///< the cells taken away and put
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
enum class Footing : std::uint8_t {
    Grass,
    DryGrass,
    Moss,
    Tundra,
    Litter,     ///< dead leaves
    WetLitter,  ///< those of a jungle, soaked
    Needles,    ///< fallen from spruces and pines
    Earth,
    Clay,
    Mud,
    Sand,
    Snow,
    Stone,
    Sandstone,
    Ice,
    SeaIce,
    Wood,
    Water,
};
inline constexpr std::size_t kFootingCount = 18;

/// A foot that comes down.
struct Footfall {
    Footing footing = Footing::Earth;
    double strength = 0.5;  ///< 0 … 1
    double pan = 0.0;       ///< the left foot a little to the left
};

/// Cells that are taken away, or put: a signal, the same whatever they are of.
struct CellSound {
    bool put = false;
    bool many = false;  ///< a ball of them at once
    double blast_kg = 0.0;  ///< if any, it is this of TNT that goes off instead, so far away (m)
    double away_m = 0.0;
};

class StepRecordings;
enum class StepTake : std::uint8_t;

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
    /// The recordings to make the steps of, before the first one: some of
    /// each (StepRecordings::complete()), or they are not used.
    void set_recordings(std::shared_ptr<const StepRecordings> recordings);
    /// A foot comes down now.
    void step(const Footfall& foot);
    /// A cell is taken away or put now: two short notes that fall, or that rise.
    /// Or something goes off, and is heard once its sound gets here.
    void edit(const CellSound& cell);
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
    /// A note of an edit.
    struct Cue {
        double wait = 0.0;  ///< until it begins (s)
        double hz = 440.0, bend = 0.0;
        double level = 0.0;  ///< 0: over
        double decay_s = 0.05;
        double t = 0.0, phase = 0.0;
    };
    /// An explosion: a crack, and a boom that gets lower and rolls away.
    struct Boom {
        double wait = 0.0;
        double level = 0.0;  ///< 0: over
        double lasts_s = 1.0;
        double t = 0.0, phase = 0.0;
        double far = 0.0;    ///< 0 … 1: the air takes its high sounds
        std::array<SoundFilter, 2> low;
    };
    /// A wave that comes in, breaks and runs back.
    struct Wave {
        double t = 0.0, period = 10.0, breaks = 4.0, size = 1.0, pan = 0.0;
    };
    /// A footfall that sounds: its heel, the foot that rolls and its toe. No
    /// two are alike: each draws its own times, pitch and loudness.
    struct Foot {
        Footing footing = Footing::Earth;
        double t = 0.0;
        double strength = 0.0;  ///< 0: over
        double pitch = 1.0;
        double toe_s = 0.09;    ///< the toe comes down this long after the heel
        double toe = 0.5;       ///< this loud
        double roll = 0.2;      ///< and the foot between them
        double decay = 1.0;     ///< how much slower than its footing's it dies away
        float grain = 0.0f;     ///< the crumb that breaks now, how fast it dies and how bright it is
        float grain_decay = 0.99f;
        float grain_bright = 0.5f;
        float thump_phase = 0.0f;
        Pair gain{};
        SoundFilter body, bright, weight;
    };
    /// A recording that plays.
    struct Playing {
        const std::vector<float>* samples = nullptr;  ///< null: over
        double at = 0.0;
        double turn = 1.0;  ///< samples of it for each one given
        Pair gain{};
        SoundFilter dull;
        float soft = 0.0f;  ///< as heard last, for the gentle dulling of them all
    };

    void ease(double seconds);
    void blip(double hz, double bend_per_s, double level, double decay_s, double pan);
    void wind(std::span<Pair> out);
    void rain(std::span<Pair> out);
    void river(std::span<Pair> out);
    void coast(std::span<Pair> out);
    void sea(std::span<Pair> out);
    void feet(std::span<Pair> out);
    /// Starts the recordings of a step, `gain` loud; false if it has none.
    bool play_step(Footing footing, double strength, double pan, double gain);
    void start(const std::vector<float>& samples, double turn, double level, double most_hz, double pan);
    /// Starts one of some recordings, any but the last one heard.
    void start(StepTake take, double rate, double level, double most_hz, double pan);
    void start_weight(double rate, double level, double pan);
    void recorded(std::span<Pair> out);
    void blips(std::span<Pair> out);
    void cues(std::span<Pair> out);
    void go_off(double kg, double away_m);
    void booms(std::span<Pair> out);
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
    std::array<Cue, 8> cues_;
    std::size_t next_cue_ = 0;
    std::array<Boom, 4> booms_;
    std::size_t next_boom_ = 0;
    std::array<Foot, 4> feet_;
    std::size_t next_foot_ = 0;
    std::shared_ptr<const StepRecordings> recordings_;
    std::array<Playing, 12> playing_;
    std::size_t next_playing_ = 0;
    std::array<std::size_t, 10> last_take_{};  ///< by StepTake, then the weight: not twice running
    /// The steps of the last moment, for the ground and what is around to give
    /// them back.
    std::vector<Pair> echo_;
    std::size_t echo_at_ = 0;
    std::array<SoundFilter, 2> echo_dull_;
    float soft_ = 1.0f;  ///< how near Playing::soft goes to each sample
    std::array<Pair, kBlock> block_{};
    std::size_t used_ = kBlock;  ///< of block_, given already
};

}  // namespace sphorex::viewer
