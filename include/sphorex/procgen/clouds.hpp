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
//    birth, so the clouds change without ever jumping. A point shows the
//    noise of the place its air was at when the pattern was born (its
//    origin), found by following the wind back in time. The origins are
//    traced from the vertices of the climate mesh and interpolated linearly
//    within its cells, so the pattern has no seams between them.
//  * Heights. Rising air cools by the dry lapse rate until it reaches its
//    dew point: there, at the lifting condensation level, the cloud's base
//    lies (cloud_base_km, above the ground or sea under it), about 125 m for
//    every kelvin between the air's temperature and its dew point. With the
//    model's saturated vapour W*(T) = W0·exp(a·T), that gap is −ln(RH)/a for
//    a relative humidity RH: damp air makes low clouds (fog where it is
//    saturated), dry air high ones. The cloud's depth holds its water
//    (cloud_depth_km): the model's cloud water, gathered under the share of
//    the sky the clouds cover, at water_content_g_m3, so the wet clouds that
//    rain tower over thin ones. No cloud rises above tropopause_km.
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
    double scale_km = 1200.0;      ///< size of the largest cloud systems (> 0)
    int octaves = 6;               ///< layers of finer detail (1 … 12)
    double lifetime_hours = 72.0;  ///< a pattern forms and dissolves in this (> 0)
    double softness = 0.3;         ///< width of the clouds' edges, share of the noise's spread (> 0, ≤ 1)
    double water_content_g_m3 = 0.2;  ///< water in a cloud (g/m³ = mm per km of depth, > 0)
    double tropopause_km = 12.0;      ///< no cloud rises above this, over the sea level (> 0)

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

    /// Where a direction falls on the climate mesh: the vertices of its cell,
    /// with linear interpolation weights, so what is sampled has no seams
    /// between the cells. Precompute it for points that are sampled often.
    struct Probe {
        Vec3 dir;                               ///< unit direction
        std::array<std::uint32_t, 3> vertex{};  ///< indices of Frame's fields
        std::array<double, 3> weight{};         ///< sum to 1
    };
    [[nodiscard]] Probe probe(const Vec3& dir) const;

    /// Where the air at a point was (unit directions) when each of the two
    /// blended patterns was born.
    using Origins = std::array<Vec3, 2>;

    /// The model's state at one time, shared by every sample of it: one
    /// value per vertex of the climate mesh, the mean of the cells around it
    /// by area (which keeps the planet's mean).
    struct Frame {
        double t_days = 0.0;
        double weather_days = 0.0;
        std::vector<double> cover;  ///< cloud cover (0..1)
        std::vector<double> rain;   ///< precipitation (mm per day)
        std::vector<Vec3> wind;     ///< cloud wind (m/s)
        std::vector<double> cloud_water;  ///< cloud water (mm, mean over the sky)
        std::vector<double> humidity;     ///< relative humidity
        std::vector<Origins> origin;      ///< of the air there
    };
    /// State at time t; the pattern is drawn at `weather_days` (see above).
    [[nodiscard]] Frame frame(double t_days, double weather_days) const;
    [[nodiscard]] Frame frame(double t_days) const { return frame(t_days, t_days); }

    struct Sample {
        double cover = 0.0;        ///< clouds at the point (0 = clear … 1 = overcast)
        double cell_cover = 0.0;   ///< the model's cover there (mean of `cover` around it)
        double rain_mm_day = 0.0;  ///< the model's precipitation there
        Vec3 wind;                 ///< the clouds' wind there (m/s, tangent)
        double cloud_water_mm = 0.0;  ///< the model's cloud water there (mm, mean over the sky)
        double humidity = 0.0;        ///< the model's relative humidity there
    };
    [[nodiscard]] Sample sample(const Probe& probe, const Frame& frame) const;
    /// Height of the cloud's base at a sample, over the ground or sea under
    /// it (km): the lifting condensation level of its air.
    [[nodiscard]] double cloud_base_km(const Sample& sample) const;
    /// Depth of the cloud at a sample (km): its water at water_content_g_m3,
    /// thinning to its edges (times its cover).
    [[nodiscard]] double cloud_depth_km(const Sample& sample) const;
    /// Height of the condensation level per kelvin between the air's
    /// temperature and its dew point (km/K): rising air cools 9.8 K/km and
    /// its dew point about 1.8 K/km, so they meet 125 m up per kelvin.
    static constexpr double kCondensationKmPerK = 0.125;
    /// sample(probe(dir), frame(t)).cover; slow when called for many points.
    [[nodiscard]] double cover(const Vec3& dir, double t_days) const;

    /// The origins of the air at a point.
    [[nodiscard]] Origins origins(const Probe& probe, const Frame& frame) const;
    /// The noise of the pattern where the air has these origins ({dir, dir} =
    /// no wind) at a weather time, normalised so its distribution does not
    /// depend on the blend (about −1 … 1).
    [[nodiscard]] double pattern(const Origins& origins, double weather_days) const;
    /// Threshold of the pattern that leaves a share `cover` of points above it.
    [[nodiscard]] double threshold(double cover) const;

private:
    /// Age of each of the two patterns, in lifetimes [0, 1).
    [[nodiscard]] std::array<double, 2> ages(double weather_days) const;
    /// Finds the mesh's vertices, shared by the cells around them.
    void find_vertices();
    /// A field of the cells at the vertices (see Frame).
    template <class T>
    [[nodiscard]] std::vector<T> at_vertices(const std::vector<T>& per_cell) const;
    /// The vertices' origins at a time, following the wind back.
    [[nodiscard]] std::vector<Origins> trace_origins(double t_days, double weather_days) const;

    std::shared_ptr<const ClimateMap> climate_;
    std::shared_ptr<const Precipitation> precipitation_;
    CloudParams params_;
    std::uint64_t seed_ = 0;
    GradientNoise noise_;
    double frequency_ = 1.0;   ///< noise frequency on the unit sphere
    double radius_m_ = 1.0;
    std::vector<Vec3> vertices_;  ///< of the climate mesh (unit directions)
    std::vector<std::array<std::uint32_t, 3>> cell_vertices_;  ///< a, b, c of each cell
    std::vector<double> vertex_area_;  ///< of the cells around each vertex
    std::vector<double> quantile_;  ///< sorted samples of pattern()
    double spread_ = 1.0;           ///< of the pattern (between its 16th and 84th percentiles)
};

}  // namespace sphorex::procgen
