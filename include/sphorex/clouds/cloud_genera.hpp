// Sphorex clouds — the genera of the clouds, and what makes them.
//
// A cloud's genus, base, depth, top and rain follow from its air alone: the
// model's cover, water, humidity, temperature and ascent there, and where
// the cloud lies in its system (a CloudSample). CloudGenera holds those
// rules, with the parameters they take (CloudParams, the precipitation's
// vapor_per_k and the climate's lapse rate); it keeps no state. CloudField
// draws the clouds with it, and solve_cloudy_climate() lets the genera of
// each cell's mean air shade and warm the climate (radiative_cover()).
#pragma once

#include "sphorex/climate/surface_climate.hpp"
#include "sphorex/climate/yearly_field.hpp"
#include "sphorex/clouds/cloud_params.hpp"
#include "sphorex/types.hpp"

#include <cstddef>
#include <cstdint>

namespace sphorex::clouds {

/// The ten genera of clouds, and none for a clear sky.
enum class CloudGenus : std::uint8_t {
    None,
    Cirrus,
    Cirrocumulus,
    Cirrostratus,
    Altocumulus,
    Altostratus,
    Nimbostratus,
    Stratocumulus,
    Stratus,
    Cumulus,
    Cumulonimbus,
};
inline constexpr int kCloudGenusCount = 11;
/// Its name ("cumulonimbus"; "none").
[[nodiscard]] const char* to_string(CloudGenus genus);
/// Its abbreviation ("Cb"; "-").
[[nodiscard]] const char* abbreviation(CloudGenus genus);

/// How a deck of a genus changes the climate, against the climate's mean
/// deck (ClimateParams::cloud_albedo and cloud_greenhouse_wm2): the share
/// of starlight it sends back and the infrared it holds back, as so many
/// mean decks.
struct CloudRadiation {
    double shade = 1.0;
    double greenhouse = 1.0;
};
[[nodiscard]] CloudRadiation radiation(CloudGenus genus);

/// The clouds at a point: the model's air there and where in its clouds
/// the point lies (CloudField::sample()), or a cell's mean air
/// (CloudGenera::mean_sample()).
struct CloudSample {
    double cover = 0.0;        ///< clouds at the point (0 = clear … 1 = overcast)
    double cell_cover = 0.0;   ///< the model's cover of its air (mean of `cover` around it)
    double rain_mm_day = 0.0;  ///< precipitation of its air, storms included
    Vec3 wind;                 ///< the clouds' wind there (m/s, tangent)
    double cloud_water_mm = 0.0;  ///< the model's cloud water of its air (mm, mean over the sky)
    double humidity = 0.0;        ///< the model's relative humidity of its air (of the column)
    /// The model's relative humidity of its air near the ground
    /// (Precipitation::surface_humidity()), which sets the clouds' base.
    double surface_humidity = 0.0;
    double thickness = 1.0;       ///< cloud water here over its mean in the clouds (0 at an edge … 2 in a core)
    double warmth_k = 0.0;        ///< temperature the storms add to the model's (K)
    double temperature_c = 15.0;  ///< the model's air temperature at the ground around (°C), storms not included
    double ascent_ms = 0.0;       ///< the model's ascent of its air (m/s; < 0 = sinking)
    double storm_ascent_ms = 0.0; ///< the model's mean ascent of the storms in its air (m/s, ≥ 0)
    // The high ice clouds over the others (see high_cell_cover()).
    double high_cover = 0.0;       ///< at the point (0 = clear … 1 = overcast)
    double high_cell_cover = 0.0;  ///< of its air (mean of `high_cover` around it)
    double high_thickness = 1.0;   ///< as `thickness`
    /// The single clouds of the systems (CloudParams::cloud_km): how much
    /// deeper than the system there this one is (0 at its edge … 2 at its
    /// core; 1 without them), for the clouds and the high clouds.
    double puff = 1.0;
    double high_puff = 1.0;
    /// How much higher (> 0) or lower its base is than its neighbours',
    /// in base_relief_km (−1 … 1; 0 without single clouds).
    double base_shift = 0.0;
};

class CloudGenera {
public:
    /// `vapor_per_k`: PrecipitationParams::vapor_per_k (the dew point of the
    /// air); `lapse_rate_k_per_km`: ClimateParams::lapse_rate_k_per_km.
    /// Throws std::invalid_argument for parameters out of range.
    CloudGenera(const CloudParams& params, double vapor_per_k, double lapse_rate_k_per_km);
    /// Those of a climate.
    CloudGenera(const CloudParams& params, const climate::SurfaceClimate& climate);

    [[nodiscard]] const CloudParams& params() const noexcept { return params_; }

    /// Whether a genus is a sheet (stratus, nimbostratus, altostratus, cirrostratus).
    [[nodiscard]] static bool is_sheet(CloudGenus genus);
    /// The most of the sky the single clouds of a genus cover where its
    /// systems fill it: 1 for the sheets, less for the heaps and the ripples,
    /// which always leave gaps between them.
    [[nodiscard]] static double small_share(CloudGenus genus);
    /// Height of the cloud's base at a sample, over CloudField::ground_km() (km): the
    /// lifting condensation level of its air, over lowest_base_km.
    [[nodiscard]] double cloud_base_km(const CloudSample& sample) const;
    /// The base of the cloud at the point of a sample, over CloudField::ground_km() (km):
    /// cloud_base_km(), base_relief_km times its base_shift higher, and half
    /// that times (1 − thickness) lower in the systems' cores; never under
    /// the ground around.
    [[nodiscard]] double local_base_km(const CloudSample& sample) const;
    /// Depth of the cloud at a sample (km): its water at water_content_g_m3,
    /// thinning to its edges (times its thickness and its cover).
    [[nodiscard]] double cloud_depth_km(const CloudSample& sample) const;
    /// Depth a cloud of a genus typically has (km): a few hundred metres for
    /// the layers, a few km for the heaps, the whole troposphere for the
    /// cumulonimbus.
    [[nodiscard]] static double typical_depth_km(CloudGenus genus);
    /// Depth of the cloud's body at a sample (km): cloud_depth_km(), which
    /// sets its genus, bent towards the typical depth of that genus: as deep
    /// as it where cloud_depth_km() is, and as the square root of their ratio
    /// times it elsewhere (four times the water, twice the depth); as
    /// cloud_depth_km() without single clouds (cloud_km 0).
    [[nodiscard]] double body_depth_km(const CloudSample& sample) const;
    /// The highest the cloud at a sample rises, over the sea level (km): a
    /// tower stops where its air is no warmer than the air around, which
    /// the strongest reach only at the tropopause. tropopause_km where the
    /// cloud is deepest (dome() at its most), down to kTopSpread of it lower
    /// where it is thinnest, so the towers do not all end at one ceiling.
    [[nodiscard]] double top_limit_km(const CloudSample& sample) const;
    /// The top of the cloud at a sample whose base is at `base_km` over the
    /// sea level (km, over it too): its body_depth_km() above the base,
    /// bending over within kTopSoftKm of top_limit_km() so that it nears it
    /// without being cut flat there, and never above it.
    [[nodiscard]] double top_km(const CloudSample& sample, double base_km) const;
    /// Share of tropopause_km under it that the thinnest towers stop.
    static constexpr double kTopSpread = 0.35;
    /// How far under top_limit_km() the tops begin to bend (km).
    static constexpr double kTopSoftKm = 1.5;
    /// Precipitation at a sample (mm per day): that of its air, gathered in
    /// the cores of its clouds (none where the sky is clear).
    [[nodiscard]] double local_rain_mm_day(const CloudSample& sample) const;
    /// How unstable the air of a sample is: > 0 it rises in heaps, < 0 it
    /// spreads in layers. Warmth, ascent and the cold air a storm brings
    /// raise it; one unit is kUnstableK of warmth, kUnstableAscentMs of
    /// ascent or kUnstableK of the storm's cold air.
    [[nodiscard]] double instability(const CloudSample& sample) const;
    /// The genus of the cloud at a sample (None where clear).
    [[nodiscard]] CloudGenus genus(const CloudSample& sample) const;
    /// The share of the sky the high clouds of a sample's air cover, from its
    /// other fields (not from its high ones): the storms' warm air
    /// (kFrontWarmthK of it at most), the storms' mean ascent over the
    /// season's mean sinking (kLiftedAscentMs of it at most), its anvils and
    /// its humidity.
    [[nodiscard]] double high_cell_cover(const CloudSample& sample) const;
    /// How much of a sample's air spreads as anvils from the tops of storms (0 … 1):
    /// unstable air, raining kAnvilRainMmDay or more (its mean rain).
    [[nodiscard]] double anvil(const CloudSample& sample) const;
    /// Height of the base of the high clouds at a sample, over CloudField::ground_km()
    /// (km): where its air is colder than kIceC, from kHighBaseKm, under the
    /// tropopause.
    [[nodiscard]] double high_base_km(const CloudSample& sample) const;
    /// Their depth (km): high_depth_km at their mean, thinning to their
    /// edges, deeper in the anvils (up to kAnvilDepth times).
    [[nodiscard]] double high_depth_km(const CloudSample& sample) const;
    /// Their genus: cirrostratus where they are a sheet (kLayerCover),
    /// cirrocumulus in unstable air away from the anvils, cirrus otherwise;
    /// None where clear.
    [[nodiscard]] CloudGenus high_genus(const CloudSample& sample) const;
    static constexpr double kFrontWarmthK = 2.0;
    static constexpr double kFrontCover = 0.85;   ///< the most the storms' warm air is covered
    static constexpr double kAnvilRainMmDay = 8.0;
    static constexpr double kAnvilCover = 0.8;    ///< the most the anvils cover
    static constexpr double kDampCover = 0.25;    ///< the most saturated air is covered
    static constexpr double kLiftedAscentMs = 0.005;
    static constexpr double kLiftedCover = 0.35;  ///< the most the storms' ascent covers
    static constexpr double kAnvilDepth = 2.5;
    /// Air warmer than this at the ground is unstable by itself (°C).
    static constexpr double kUnstableFromC = 18.0;
    static constexpr double kUnstableK = 8.0;
    static constexpr double kUnstableAscentMs = 0.004;
    /// Bases of the middle and high clouds over the ground around (km).
    static constexpr double kMiddleBaseKm = 2.5;
    static constexpr double kHighBaseKm = 4.5;
    /// Thin clouds colder than this at their base are of ice (°C), and so
    /// are clouds thinner than kThinKm.
    static constexpr double kIceC = -25.0;
    static constexpr double kThinKm = 1.5;
    /// Deeper clouds tower: cumulonimbus where they rain hard, nimbostratus
    /// or altostratus where the air is stable (km).
    static constexpr double kDeepKm = 5.0;
    /// Layers cover at least this share of the sky (of `cell_cover`).
    static constexpr double kLayerCover = 0.75;
    /// Middle clouds are a sheet (altostratus) from this share (of `cell_cover`).
    static constexpr double kSheetCover = 0.6;
    /// Nimbostratus rain at least this, and cumulonimbus kStormRainMmDay
    /// (mm per day, local_rain_mm_day).
    static constexpr double kRainingMmDay = 3.0;
    static constexpr double kStormRainMmDay = 20.0;
    /// Stratus: low layers, their base within this of lowest_base_km (damp
    /// air), and shallower than kDeepKm (km).
    static constexpr double kStratusBaseKm = 0.4;
    /// Height of the condensation level per kelvin between the air's
    /// temperature and its dew point (km/K): rising air cools 9.8 K/km and
    /// its dew point about 1.8 K/km, so they meet 125 m up per kelvin.
    static constexpr double kCondensationKmPerK = 0.125;
    /// What the climate sees of the clouds of its cells: the cover of mean
    /// decks (ClimateInputs::cloud_shade and cloud_greenhouse) that would
    /// shade and warm as much as the genera of each cell's mean air, its
    /// clouds and its high clouds over them (no storms), blended with its
    /// plain cover by genus_feedback. Of every snapshot and mesh cell of the
    /// climate, as its cloud cover (SampleKind::Mean).
    struct RadiativeCover {
        climate::YearlyField<double> shade, greenhouse;
    };
    [[nodiscard]] RadiativeCover radiative_cover(const climate::SurfaceClimate& climate) const;
    /// The mean air of a climate cell at snapshot k, as a sample in its clouds.
    [[nodiscard]] CloudSample mean_sample(const climate::SurfaceClimate& climate, int k, MeshCellIndex cell) const;

    /// How much deeper than the mean a cloud is, from the thickness of its
    /// system and the puff of its single cloud: a dome over each single
    /// cloud, the root of their product (mean 1, at most 2.25); the
    /// thickness alone without single clouds.
    [[nodiscard]] double dome(double thickness, double puff) const;

private:
    CloudParams params_;
    double vapor_per_k_ = 0.0;
    double lapse_rate_k_per_km_ = 0.0;
};

}  // namespace sphorex::clouds
