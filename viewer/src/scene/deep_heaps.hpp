// Sphorex Viewer — the heaps of a deep planet (cumulus and cumulonimbus)
// as clouds of rising air. Free of any windowing dependency.
//
// A heap is the top of a thermal: a bubble of air the ground warmed, which
// rises, cools by the dry lapse rate and, at the lifting condensation level
// of its air, the base of the clouds (WeatherPoint::base_m), begins to make
// cloud. So every heap of a place has a flat base at about one height; each
// is a little higher or lower than its neighbours', as its air is a little
// drier or damper. It goes on rising, now in bubbles that swell out of the
// one before, as long as its air is warmer than the air around: the
// strongest reach the top of the place's clouds (WeatherPoint::top_m), most
// stop well under it. What it makes is a stack of bubbles, the higher
// narrower, a little tilted, each with smaller ones bulging from its upper
// side and smaller ones from theirs: the cauliflower of a cumulus.
//
//  * Where. The thermals rise at points scattered over the planet from its
//    seed: one per cell of a grid in space that touches its sea level,
//    jittered in it, so that they are as many on every square metre. There
//    are grids of many spacings, half an octave apart: the thermals of a
//    place are on the one as wide as its clouds are deep, so that its heaps
//    are about as wide as they are deep, of any size. Each rises if a draw
//    of its own is under the chance that makes its heaps cover the share of
//    the sky the map says, on average (their mean footprint is measured
//    once, as the noise's spread is).
//  * When. A heap lives less than an hour: it grows from a small one to
//    its full height in its first share of it, and its bubbles shrink and
//    fray as it dissolves at its end. The thermals of `sets` sets of grids
//    rise in epochs of epoch_hours, the sets' epochs a share of one apart,
//    each at a time of its own in its epoch; so there are always heaps
//    being born, growing and dying, and never all at once. Each drifts
//    with the wind from where it was at the middle of its epoch.
//  * Rain. The deeper heaps of a place whose clouds rain, in their prime,
//    rain under their core, to the ground.
//
// Seen from far, in cells larger than its smallest heaps, a place's heaps
// are fewer and wider, as deep and covering as much of the sky.
//
// The numbers of all this are HeapParams'. The same seed, parameters, map
// and time give the same heaps.
#pragma once

#include <sphorex/clouds.hpp>
#include <sphorex/types.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace sphorex::viewer {

class WeatherMap;
struct WeatherPoint;

/// Whether the clouds of a genus rise as heaps of thermals (cumulus,
/// cumulonimbus).
[[nodiscard]] constexpr bool is_convective(clouds::CloudGenus genus) noexcept {
    return genus == clouds::CloudGenus::Cumulus || genus == clouds::CloudGenus::Cumulonimbus;
}

/// A heap's bubble: half an ellipsoid's width `r_m` across and `v_m` up and
/// down from its middle, over the unit direction `dir`, `z_m` over the sea
/// level.
struct HeapBubble {
    Vec3 dir;
    double z_m = 0.0;
    double r_m = 0.0;
    double v_m = 0.0;
};

struct Heap {
    Vec3 dir;              ///< the middle of its base (unit)
    double reach_m = 0.0;  ///< its bubbles lie within this of it, across
    double base_m = 0.0;   ///< over the sea level: its bubbles are cut flat there
    double top_m = 0.0;
    clouds::CloudGenus genus = clouds::CloudGenus::Cumulus;
    double rain_reach_m = 0.0;  ///< it rains within this of its middle (0: it does not)
    double rain_from_m = 0.0;   ///< down to this height
    bool snow = false;          ///< what falls is snow
    std::vector<HeapBubble> bubbles;
};

/// The heaps around a place at one time, for the columns of the sky there.
class Heaps {
public:
    Heaps() = default;
    /// Those within `radius_m` of `centre` (unit), on a planet whose sea has
    /// this radius.
    Heaps(const Vec3& centre, double radius_m, double sea_radius_m, std::vector<Heap> heaps);

    [[nodiscard]] const std::vector<Heap>& list() const noexcept { return heaps_; }
    [[nodiscard]] const Vec3& centre() const noexcept { return centre_; }
    [[nodiscard]] double radius_m() const noexcept { return radius_m_; }
    /// Whether every heap over a direction (unit) is among these.
    [[nodiscard]] bool holds(const Vec3& dir) const noexcept;

    /// What the heaps make of a column over a direction (unit): their cloud,
    /// from the lowest base over it to the highest top, and their rain.
    struct Column {
        double from_m = 0.0;
        double to_m = 0.0;  ///< none if not over from_m
        clouds::CloudGenus genus = clouds::CloudGenus::None;
        bool rains = false;
        double rain_from_m = 0.0;
        bool snow = false;
    };
    [[nodiscard]] Column column(const Vec3& dir) const;

    /// A bubble over a direction: its middle's height and how far up and
    /// down from it it reaches (m), `room`: one less the square of the share
    /// of its radius the direction is from its middle (so 1 − room − ((h −
    /// z)/v)² … its field at a height h is room − ((h − z)/v)², > 0 within
    /// it), and its heap's base and genus.
    struct Over {
        double z_m = 0.0;
        double v_m = 0.0;
        double room = 0.0;
        double base_m = 0.0;
        clouds::CloudGenus genus = clouds::CloudGenus::Cumulus;
    };
    /// Those over a direction (unit), into `out` (cleared first).
    void over(const Vec3& dir, std::vector<Over>& out) const;

private:
    Vec3 centre_;
    Vec3 east_, north_;
    double radius_m_ = 0.0;
    double sea_radius_m_ = 1.0;
    std::vector<Heap> heaps_;
    // Which heaps reach over each bin of a square grid on the plane that
    // touches the planet at the centre.
    static constexpr int kBins = 32;
    double half_width_m_ = 0.0;
    std::vector<std::vector<std::uint32_t>> bins_;
};

/// The numbers of the heaps (deep.heaps.* in a parameter file).
struct HeapParams {
    /// A heap's thermal rises, and the heap lives, within an epoch this long.
    double epoch_hours = 1.0;
    /// Sets of grids whose epochs are a share of one apart.
    int sets = 3;
    /// A heap lives this share of its epoch, at least and at most.
    double shortest_life = 0.4;
    double longest_life = 0.95;
    /// The finest grid's spacing (m), and the number of grids, each half an
    /// octave coarser than the one before.
    double finest_spacing_m = 300.0;
    int grids = 14;
    /// The thermals of a place lie on the grid this many times as wide as its
    /// clouds are deep …
    double spacing_per_depth = 0.5;
    /// … or as many times a cell as wide, at least: seen from far, the heaps
    /// are fewer and wider.
    double spacing_per_cell = 4.0;
    /// The thermals leave at least this share of the sky clear.
    double most_cover = 0.95;
    /// A heap is this many times as wide (its radius) as it is deep.
    double radius_per_depth = 0.6;
    /// Bubbles stacked at most; the most a stack leans, in metres across
    /// per metre up; bubbles bulging from each of a stack's, and from each
    /// of theirs.
    int most_stacked = 6;
    double lean_most = 0.2;
    int children = 10;
    int grandchildren = 6;
    /// Its share of its life it grows in, and from what share on it dissolves.
    double growing = 0.4;
    double dissolving = 0.75;
    /// The bases of the heaps of a place are this much higher or lower (m) …
    double base_spread_m = 50.0;
    /// … and it rains under those at least this share as deep as the
    /// deepest and raining_m deep (shallower ones hold too little water for
    /// drops to grow), from their bases' middle this share of their radius
    /// wide.
    double rain_depth = 0.5;
    double raining_m = 2000.0;
    double rain_width = 0.6;
    /// Heaps this deep are cumulonimbus, where the place's are (m).
    double tower_m = 5000.0;

    /// A heap's bubbles lie within this many times its grid's spacing of
    /// its middle (a bound, with room to spare, of how far its stack leans
    /// and its bubbles bulge).
    [[nodiscard]] double reach_per_spacing() const noexcept {
        return 1.6 * (2.5 * radius_per_depth + lean_most) / spacing_per_depth;
    }
    /// Throws std::invalid_argument, naming the first, for numbers that
    /// make no heaps (none of them ≤ 0, lives and stages out of order…).
    void check() const;

    friend bool operator==(const HeapParams&, const HeapParams&) = default;
};

class HeapField {
public:
    /// `seed`: the planet's. Throws std::invalid_argument for parameters
    /// that do not pass HeapParams::check().
    explicit HeapField(std::uint64_t seed, const HeapParams& params = {});

    [[nodiscard]] const HeapParams& params() const noexcept { return params_; }

    /// The heaps within `radius_m` of a direction (unit) at a weather time,
    /// with the map's weather, on a planet whose sea has this radius. `cell_m`:
    /// the size of the cells they are seen in (0: the finest); their
    /// bubbles smaller than half one are left out. `ceiling_m`: none rises
    /// over it. `rain_from_mm_day`: the least that rains; `falling`: with the
    /// rain and snow. `systems`, if given, says whether a heap rising over
    /// a direction, in a place's weather, is within a system of the clouds:
    /// those out of them do not rise, and those in them are as many more as
    /// make the heaps cover the place's share of the sky on average
    /// (WeatherPoint::cover over its system_cover).
    using Systems = std::function<bool(const Vec3& dir, const WeatherPoint& place)>;
    [[nodiscard]] Heaps near(const WeatherMap& map, const Vec3& dir, double radius_m, double sea_radius_m,
                             double weather_days, double cell_m, double ceiling_m, double rain_from_mm_day,
                             bool falling, const Systems& systems = {}) const;

    /// A heap of a place's weather, its base's middle over `dir` (unit), at
    /// a stage of its life (0 … 1), from its own seed. `wider`: how many
    /// times as wide as its depth would make it (≥ 1); `cell_m`, `ceiling_m`
    /// and `rain_from_mm_day` as near()'s (infinite: no rain).
    [[nodiscard]] Heap make(const WeatherPoint& place, const Vec3& dir, double sea_radius_m, double stage,
                                   std::uint64_t seed, double wider, double cell_m, double ceiling_m,
                                   double rain_from_mm_day) const;
    /// The rain reaches this far under the ground around (m), where the
    /// cells of the ground hide it.
    static constexpr double kRainUnderGroundM = 1500.0;

    /// Mean area a heap of a place covers, over the square of the radius the
    /// place's depth gives (radius_per_depth times it), over its life.
    [[nodiscard]] double footprint() const noexcept { return footprint_; }

private:
    HeapParams params_;
    std::uint64_t seed_;
    double footprint_ = 1.0;
};

}  // namespace sphorex::viewer
