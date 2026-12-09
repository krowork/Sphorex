// Sphorex procgen — the clouds as seen: a seeded pattern on the cloud model.
//
// Precipitation (precipitation.hpp) gives the cloud cover of each cell of the
// climate mesh, cells hundreds of kilometres across. CloudField draws the
// clouds inside them at any direction and time:
//
//  * Pattern. Seeded fractal noise (GradientNoise::fbm), its largest features
//    scale_km across and `octaves` layers of finer detail. A point is cloudy
//    where the noise is above the threshold that leaves exactly the cell's
//    cover above it (the noise's own distribution is measured once, so the
//    clouds hide the share of the sky the model says, on average). Edges
//    fade over `softness` of that distribution.
//  * Motion. The pattern drifts with the clouds' wind (the model's wind times
//    cloud_wind_scale, interpolated in space and time), so the clouds move
//    across the planet and, where it blows onshore, over the coasts. Every
//    lifetime_hours a new pattern forms while the old one dissolves: two
//    patterns half a lifetime apart are blended, each carried from its own
//    birth (a "flow map"), so the clouds change without ever jumping.
//  * Heights. A cloud rises from base_km above the sea level; its top climbs
//    with its cover and its rain up to top_km (cloud_top_km): thin, broken
//    clouds stay low, overcast rain clouds tower. Mountains reach into them.
//  * Weather. The noise has its own clock (the `weather_days` of frame()).
//    It is usually the time, but can be held still when the time runs too
//    fast to follow single clouds; the cover then follows only the seasons.
//
// The same seed gives the same clouds at the same time on every platform.
#pragma once

#include "sphorex/procgen/climate_map.hpp"
#include "sphorex/procgen/noise.hpp"
#include "sphorex/procgen/precipitation.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace sphorex::procgen {

struct CloudParams {
    double scale_km = 2500.0;      ///< size of the largest cloud systems (> 0)
    int octaves = 6;               ///< layers of finer detail (1 … 12)
    double lifetime_hours = 48.0;  ///< a pattern forms and dissolves in this (> 0)
    double softness = 0.3;         ///< width of the clouds' edges, share of the noise's spread (> 0, ≤ 1)
    double base_km = 1.0;          ///< cloud base above the sea level (≥ 0)
    double top_km = 10.0;          ///< top of an overcast, raining cloud above the sea level (> base_km)

    friend bool operator==(const CloudParams&, const CloudParams&) = default;
};

class CloudField {
public:
    /// Clouds of `precipitation`, solved on `climate`'s mesh. `seed`: e.g. the
    /// planet's seed (a sub-stream of it is used). Throws std::invalid_argument
    /// for parameters out of range, no model, or a model of another mesh.
    CloudField(std::shared_ptr<const ClimateMap> climate, std::shared_ptr<const Precipitation> precipitation,
               const CloudParams& params, std::uint64_t seed);

    [[nodiscard]] const CloudParams& params() const noexcept { return params_; }
    [[nodiscard]] const Precipitation& precipitation() const noexcept { return *precipitation_; }

    /// Where a direction falls on the climate mesh: its cell and three
    /// neighbours, with interpolation weights (as ClimateMap's columns).
    /// Precompute it for points that are sampled often.
    struct Probe {
        Vec3 dir;                               ///< unit direction
        std::array<std::uint32_t, 4> cell{};
        std::array<double, 4> weight{};          ///< sum to 1
    };
    [[nodiscard]] Probe probe(const Vec3& dir) const;

    /// The model's per-cell state at one time, shared by every sample of it.
    struct Frame {
        double t_days = 0.0;
        double weather_days = 0.0;
        std::vector<double> cover;  ///< cloud cover of each cell (0..1)
        std::vector<double> rain;   ///< precipitation of each cell (mm per day)
        std::vector<Vec3> wind;     ///< cloud wind of each cell (m/s)
    };
    /// State at time t; the pattern is drawn at `weather_days` (see above).
    [[nodiscard]] Frame frame(double t_days, double weather_days) const;
    [[nodiscard]] Frame frame(double t_days) const { return frame(t_days, t_days); }

    struct Sample {
        double cover = 0.0;        ///< clouds at the point (0 = clear … 1 = overcast)
        double cell_cover = 0.0;   ///< the model's cover there (mean of `cover` around it)
        double rain_mm_day = 0.0;  ///< the model's precipitation there
        Vec3 wind;                 ///< the clouds' wind there (m/s, tangent)
    };
    [[nodiscard]] Sample sample(const Probe& probe, const Frame& frame) const;
    /// Top of the cloud at a sample (km above the sea level; its base is
    /// params().base_km): base_km for no cloud, rising with the cover and the
    /// rain to top_km.
    [[nodiscard]] double cloud_top_km(const Sample& sample) const;
    /// sample(probe(dir), frame(t)).cover; slow when called for many points.
    [[nodiscard]] double cover(const Vec3& dir, double t_days) const;

    /// The noise of the pattern at a point and weather time, normalised so
    /// its distribution does not depend on the blend (about −1 … 1).
    [[nodiscard]] double pattern(const Vec3& dir, const Vec3& wind_ms, double weather_days) const;
    /// Threshold of the pattern that leaves a share `cover` of points above it.
    [[nodiscard]] double threshold(double cover) const;

private:
    std::shared_ptr<const ClimateMap> climate_;
    std::shared_ptr<const Precipitation> precipitation_;
    CloudParams params_;
    std::uint64_t seed_ = 0;
    GradientNoise noise_;
    double frequency_ = 1.0;   ///< noise frequency on the unit sphere
    double radius_m_ = 1.0;
    std::vector<CellId> ids_;  ///< the mesh's cells, sorted
    std::vector<Vec3> centre_;
    std::vector<double> quantile_;  ///< sorted samples of pattern()
    double spread_ = 1.0;           ///< of the pattern (between its 16th and 84th percentiles)
};

}  // namespace sphorex::procgen
