// Sphorex clouds — the clouds as seen: a seeded pattern on the cloud model.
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
//  * Motion. The pattern drifts with the wind at the clouds' own height
//    (Precipitation::wind_aloft_sample()): low clouds with the wind near the
//    surface, tall ones with the stronger westerlies aloft. Every
//    lifetime_hours a new pattern forms while the old one dissolves: two
//    patterns half a lifetime apart are blended, so the clouds change
//    without ever jumping. Each is laid out at the middle of its life, when
//    it shows most: a point shows the noise, and has the model's cover,
//    water, humidity and rain, of the place its air is at then (its origin),
//    found by following the wind from there. Whole cloud masses therefore
//    travel, upwind of where the model has them while they form and downwind
//    while they dissolve, and on average stay where it has them. The origins
//    are traced from the vertices of a mesh finer than the climate's and
//    interpolated linearly within its cells, so the clouds have no seams.
//  * Storms. The model only has the mean winds of the season. The travelling
//    lows that make the weather of the mid-latitudes are added here: up to
//    `storms` in each hemisphere, born where the westerly shear that feeds
//    them is strongest, carried by the wind at kSteeringKm for storm_days,
//    growing and fading. Their winds turn around them (storm_wind_ms at
//    storm_radius_km; anticlockwise in the north) and wind the clouds into
//    spirals, with more clouds ahead of them and towards the pole and
//    clearer skies behind. They come from the seed.
//  * Weather of the storms (weather()). It rains harder under their clouds
//    and less around and behind them: at every moment they only move the
//    model's rain about, its total stays. Their winds bring air from other
//    latitudes, carried for storm_air_hours along the zonal mean
//    temperature: warm ahead of them, cold behind. This is the weather of
//    the moment, not the climate: the model, whose mean rain already has the
//    storm tracks, and the rivers, the snow and the ice do not see it.
//  * Heights. Rising air cools by the dry lapse rate until it reaches its
//    dew point: there, at the lifting condensation level, the cloud's base
//    lies (cloud_base_km, above the land or sea around it), about 125 m for
//    every kelvin between the air's temperature and its dew point. With the
//    model's saturated vapour W*(T) = W0·exp(a·T), that gap is −ln(RH)/a for
//    a relative humidity RH: damp air makes low clouds, dry
//    air high ones. All of them lie lowest_base_km higher than that, the base
//    of the clouds of saturated air. They are level over the ground around
//    (ground_km, its mean over hundreds of kilometres), not over each slope,
//    so high peaks reach into the low clouds or stand above them. The cloud's depth holds its water
//    (cloud_depth_km): the model's cloud water, gathered under the share of
//    the sky the clouds cover, at water_content_g_m3, so the wet clouds that
//    rain tower over thin ones. Within the clouds it grows with the noise,
//    from none at their edges to twice the mean in their cores, so that an
//    overcast sky has a relief, which drifts too. The systems of the cover
//    pattern break into single clouds about cloud_km across, each a dome
//    from its edge to its core, with gaps between the heaps and ripples even
//    where they fill the sky; each has its own base (local_base_km), up to
//    base_relief_km higher or lower than its neighbours' and about level
//    across it, so that the bases of the low clouds are not one ceiling.
//    No cloud rises above tropopause_km, and only the deepest towers near
//    it: the others stop lower (top_limit_km), so that they do not all end
//    at one ceiling.
//  * Genera. Each cloud is one of the ten genera (genus()), from its height,
//    its depth, the share of the sky its kind covers, its rain and how
//    unstable its air is (instability()): warm air, rising air and the cold
//    air behind a storm make heaps (cumulus, and cumulonimbus where they are
//    deep and rain); cold air, sinking air and the warm air ahead of a storm
//    make layers (stratus, stratocumulus, nimbostratus where they are deep
//    and rain). Over kMiddleBaseKm they are middle clouds (altostratus,
//    altocumulus); over kHighBaseKm, or thin and colder than kIceC, they are
//    of ice (cirrus, cirrocumulus, cirrostratus).
//  * High clouds. Over all of them a second, thin layer of ice may lie, with
//    a pattern of its own (finer, elsewhere in the noise), where the air is
//    colder than kIceC (high_base_km). It covers a share of the sky of its
//    own (high_cell_cover): the sheets of ice that spread ahead of the
//    storms, in the warm air they bring (warm fronts: cirrus, then
//    cirrostratus); the anvils that spread from the tops of the storms of
//    warm, unstable and rainy air (anvil()); and some thin cirrus wherever
//    the air is damp. Its genus is high_genus(). It drifts with the clouds
//    under it. high_depth_km is its depth at its mean (0 = no high clouds).
//  * Climate. Each genus shades the surface and holds its infrared back
//    in its own way (radiation()): low, thick, warm-topped layers send much
//    starlight back and hold little infrared; thin, cold, high ice lets the
//    starlight through and holds much infrared; towers do both. The climate
//    sees the genera of its cells' mean air, in both layers
//    (radiative_cover()), through solve_cloudy_climate().
//  * Rain. The model's rain is a smooth mean over its cells, dry sky included.
//    It falls from the clouds' cores (local_rain_mm_day): it grows with the
//    square of their thickness, scaled so that the mean stays close to the
//    model's. Less than rain_from_mm_day is not shown as rain.
//  * Weather. The noise has its own clock (the `weather_days` of frame()).
//    It is usually the time, but can be held still when the time runs too
//    fast to follow single clouds; the cover then follows only the seasons.
//
// The same seed gives the same clouds at the same time on every platform.
#pragma once

#include "sphorex/clouds/cloud_params.hpp"
#include "sphorex/clouds/cloudy_climate.hpp"
#include "sphorex/terrain/noise.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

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

class CloudField {
public:
    /// The clouds of `climate`. `seed`: e.g. the planet's seed (a sub-stream
    /// of it is used). Throws std::invalid_argument for parameters out of
    /// range or an empty climate.
    CloudField(CloudyClimate climate, const CloudParams& params, std::uint64_t seed);

    [[nodiscard]] const CloudParams& params() const noexcept { return params_; }
    [[nodiscard]] const climate::Precipitation& precipitation() const noexcept { return climate_.precipitation(); }

    /// Where a direction falls on the clouds' mesh: the vertices of its cell,
    /// with linear interpolation weights, so what is sampled has no seams
    /// between the cells. Precompute it for points that are sampled often.
    struct Probe {
        Vec3 dir;                               ///< unit direction
        std::array<std::uint32_t, 3> vertex{};  ///< indices of Frame's fields
        std::array<double, 3> weight{};         ///< sum to 1
    };
    [[nodiscard]] Probe probe(const Vec3& dir) const;

    /// Where the air at a point is (unit directions) at the middle of the
    /// life of each of the two blended patterns.
    using Origins = std::array<Vec3, 2>;

    /// The model's state at one time, shared by every sample of it: one
    /// value per vertex of the clouds' mesh. All but the wind and the warmth are those the air there
    /// brings from its two origins, blended as the patterns are.
    struct Frame {
        double t_days = 0.0;
        double weather_days = 0.0;
        std::vector<double> cover;  ///< cloud cover (0..1)
        std::vector<double> rain;   ///< precipitation, storms included (mm per day)
        std::vector<Vec3> wind;     ///< wind at the clouds' height, storms included (m/s)
        std::vector<double> cloud_water;  ///< cloud water (mm, mean over the sky)
        std::vector<double> humidity;     ///< relative humidity
        std::vector<double> temperature_c;  ///< of the air over the land and sea around (°C)
        std::vector<double> ascent_ms;      ///< of the air, forced by convergence and slopes (m/s; < 0 = sinking)
        std::vector<double> warmth_k;     ///< temperature the storms add to the model's (K)
        std::vector<Origins> origin;      ///< of the air there
    };
    /// A travelling low at one moment.
    struct Storm {
        Vec3 center;            ///< unit direction
        double strength = 0.0;  ///< of its winds and clouds (0 … about 1)
        double turn = 1.0;      ///< +1 = anticlockwise seen from above (north), −1 = clockwise
    };
    /// The lows alive at a weather time, in the winds of time t.
    [[nodiscard]] std::vector<Storm> storms(double t_days, double weather_days) const;
    /// Height of the wind that carries the storms (km).
    static constexpr double kSteeringKm = 4.0;

    /// What the lows do to the weather at one moment: one value per vertex of
    /// the clouds' mesh, read at a point with at().
    struct Weather {
        double t_days = 0.0;
        double weather_days = 0.0;
        std::vector<double> rain;      ///< precipitation over the model's (1 = the same)
        std::vector<double> warmth_k;  ///< temperature over the model's (K)
    };
    [[nodiscard]] Weather weather(double t_days, double weather_days) const;
    /// A field of the vertices of the clouds' mesh at a point.
    template <class T>
    [[nodiscard]] static T at(const Probe& p, const std::vector<T>& field) {
        return field[p.vertex[0]] * p.weight[0] + field[p.vertex[1]] * p.weight[1] + field[p.vertex[2]] * p.weight[2];
    }
    /// The most the storms warm or cool the air (K).
    static constexpr double kMaxStormWarmth = 15.0;

    /// State at time t; the pattern is drawn at `weather_days` (see above).
    [[nodiscard]] Frame frame(double t_days, double weather_days) const;
    [[nodiscard]] Frame frame(double t_days) const { return frame(t_days, t_days); }

    struct Sample {
        double cover = 0.0;        ///< clouds at the point (0 = clear … 1 = overcast)
        double cell_cover = 0.0;   ///< the model's cover of its air (mean of `cover` around it)
        double rain_mm_day = 0.0;  ///< precipitation of its air, storms included
        Vec3 wind;                 ///< the clouds' wind there (m/s, tangent)
        double cloud_water_mm = 0.0;  ///< the model's cloud water of its air (mm, mean over the sky)
        double humidity = 0.0;        ///< the model's relative humidity of its air
        double thickness = 1.0;       ///< cloud water here over its mean in the clouds (0 at an edge … 2 in a core)
        double warmth_k = 0.0;        ///< temperature the storms add to the model's (K)
        double temperature_c = 15.0;  ///< the model's air temperature at the ground around (°C), storms not included
        double ascent_ms = 0.0;       ///< the model's ascent of its air (m/s; < 0 = sinking)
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
    /// The clouds at a point. Within the systems of the cover pattern they
    /// are broken into single clouds about CloudParams::cloud_km across (a
    /// smooth pattern of their own), as many as the cover there says: heaps
    /// and their kin (cumulus, cumulonimbus, stratocumulus, altocumulus,
    /// cirrus, cirrocumulus) stand apart, and sheets (stratus, nimbostratus,
    /// altostratus, cirrostratus) are whole but for a few holes where they
    /// are thin. `cover` and `high_cover` are those of the single clouds,
    /// `puff` and `high_puff` their depth and `base_shift` their base;
    /// `thickness` stays the system's.
    [[nodiscard]] Sample sample(const Probe& probe, const Frame& frame) const;
    /// Whether a genus is a sheet (stratus, nimbostratus, altostratus, cirrostratus).
    [[nodiscard]] static bool is_sheet(CloudGenus genus);
    /// The most of the sky the single clouds of a genus cover where its
    /// systems fill it: 1 for the sheets, less for the heaps and the ripples,
    /// which always leave gaps between them.
    [[nodiscard]] static double small_share(CloudGenus genus);
    /// Mean height of the land (with its ice sheets) and sea around a point,
    /// over the sea level (km): that of the climate's cells, hundreds of
    /// kilometres across, without seams between them.
    [[nodiscard]] double ground_km(const Probe& probe) const { return at(probe, ground_km_); }
    /// Height of the cloud's base at a sample, over ground_km() (km): the
    /// lifting condensation level of its air, over lowest_base_km.
    [[nodiscard]] double cloud_base_km(const Sample& sample) const;
    /// The base of the cloud at the point of a sample, over ground_km() (km):
    /// cloud_base_km(), base_relief_km times its base_shift higher, and half
    /// that times (1 − thickness) lower in the systems' cores; never under
    /// the ground around.
    [[nodiscard]] double local_base_km(const Sample& sample) const;
    /// Depth of the cloud at a sample (km): its water at water_content_g_m3,
    /// thinning to its edges (times its thickness and its cover).
    [[nodiscard]] double cloud_depth_km(const Sample& sample) const;
    /// Depth a cloud of a genus typically has (km): a few hundred metres for
    /// the layers, a few km for the heaps, the whole troposphere for the
    /// cumulonimbus.
    [[nodiscard]] static double typical_depth_km(CloudGenus genus);
    /// Depth of the cloud's body at a sample (km): cloud_depth_km(), which
    /// sets its genus, bent towards the typical depth of that genus: as deep
    /// as it where cloud_depth_km() is, and as the square root of their ratio
    /// times it elsewhere (four times the water, twice the depth); as
    /// cloud_depth_km() without single clouds (cloud_km 0).
    [[nodiscard]] double body_depth_km(const Sample& sample) const;
    /// The highest the cloud at a sample rises, over the sea level (km): a
    /// tower stops where its air is no warmer than the air around, which
    /// the strongest reach only at the tropopause. tropopause_km where the
    /// cloud is deepest (dome() at its most), down to kTopSpread of it lower
    /// where it is thinnest, so the towers do not all end at one ceiling.
    [[nodiscard]] double top_limit_km(const Sample& sample) const;
    /// The top of the cloud at a sample whose base is at `base_km` over the
    /// sea level (km, over it too): its body_depth_km() above the base,
    /// bending over within kTopSoftKm of top_limit_km() so that it nears it
    /// without being cut flat there, and never above it.
    [[nodiscard]] double top_km(const Sample& sample, double base_km) const;
    /// Share of tropopause_km under it that the thinnest towers stop.
    static constexpr double kTopSpread = 0.35;
    /// How far under top_limit_km() the tops begin to bend (km).
    static constexpr double kTopSoftKm = 1.5;
    /// Precipitation at a sample (mm per day): that of its air, gathered in
    /// the cores of its clouds (none where the sky is clear).
    [[nodiscard]] double local_rain_mm_day(const Sample& sample) const;
    /// How unstable the air of a sample is: > 0 it rises in heaps, < 0 it
    /// spreads in layers. Warmth, ascent and the cold air a storm brings
    /// raise it; one unit is kUnstableK of warmth, kUnstableAscentMs of
    /// ascent or kUnstableK of the storm's cold air.
    [[nodiscard]] double instability(const Sample& sample) const;
    /// The genus of the cloud at a sample (None where clear).
    [[nodiscard]] CloudGenus genus(const Sample& sample) const;
    /// The share of the sky the high clouds of a sample's air cover, from its
    /// other fields (not from its high ones): the storms' warm air
    /// (kFrontWarmthK of it at most), its anvils and its humidity.
    [[nodiscard]] double high_cell_cover(const Sample& sample) const;
    /// How much of a sample's air spreads as anvils from the tops of storms (0 … 1):
    /// unstable air, raining kAnvilRainMmDay or more (its mean rain).
    [[nodiscard]] double anvil(const Sample& sample) const;
    /// Height of the base of the high clouds at a sample, over ground_km()
    /// (km): where its air is colder than kIceC, from kHighBaseKm, under the
    /// tropopause.
    [[nodiscard]] double high_base_km(const Sample& sample) const;
    /// Their depth (km): high_depth_km at their mean, thinning to their
    /// edges, deeper in the anvils (up to kAnvilDepth times).
    [[nodiscard]] double high_depth_km(const Sample& sample) const;
    /// Their genus: cirrostratus where they are a sheet (kLayerCover),
    /// cirrocumulus in unstable air away from the anvils, cirrus otherwise;
    /// None where clear.
    [[nodiscard]] CloudGenus high_genus(const Sample& sample) const;
    static constexpr double kFrontWarmthK = 4.0;
    static constexpr double kFrontCover = 0.85;   ///< the most the storms' warm air is covered
    static constexpr double kAnvilRainMmDay = 8.0;
    static constexpr double kAnvilCover = 0.8;    ///< the most the anvils cover
    static constexpr double kDampCover = 0.25;    ///< the most saturated air is covered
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
    [[nodiscard]] RadiativeCover radiative_cover() const;
    /// The mean air of a climate cell at snapshot k, as a sample in its clouds.
    [[nodiscard]] Sample mean_sample(int k, std::size_t cell) const;
    /// sample(probe(dir), frame(t)).cover; slow when called for many points.
    [[nodiscard]] double cover(const Vec3& dir, double t_days) const;

    /// The origins of the air at a point.
    [[nodiscard]] Origins origins(const Probe& probe, const Frame& frame) const;
    /// The noise of the pattern where the air has these origins ({dir, dir} =
    /// no wind) at a weather time, normalised so its distribution does not
    /// depend on the blend (about −1 … 1).
    /// `layer`: 0 for the clouds, 1 for the high ones (a finer pattern, elsewhere).
    /// `scale_km` > 0: a smooth pattern of that size instead (layers 2 and 3:
    /// the single clouds of the clouds and of the high ones; 4: their bases).
    [[nodiscard]] double pattern(const Origins& origins, double weather_days, int layer = 0,
                                 double scale_km = 0.0) const;
    /// How much deeper than the mean a cloud is, from the thickness of its
    /// system and the puff of its single cloud: a dome over each single
    /// cloud, the root of their product (mean 1, at most 2.25); the
    /// thickness alone without single clouds.
    [[nodiscard]] double dome(double thickness, double puff) const;
    /// Threshold of the pattern that leaves a share `cover` of points above it.
    [[nodiscard]] double threshold(double cover) const;
    /// Share of points where the pattern is above `noise` (threshold()'s inverse).
    [[nodiscard]] double share_above(double noise) const;

private:
    /// Age of each of the two patterns, in lifetimes [0, 1).
    [[nodiscard]] std::array<double, 2> ages(double weather_days) const;
    /// How much a pattern shows at an age: from 0 at its birth to 1 at the
    /// middle of its life and back. The two patterns' add up to 1.
    [[nodiscard]] static double presence(double age);
    /// The model's state at the vertices of the climate mesh.
    struct Model {
        std::vector<double> cover, rain, cloud_water, humidity, temperature, ascent;
        std::vector<Vec3> wind;      ///< at the clouds' height
        std::vector<Vec3> steering;  ///< at kSteeringKm
        std::vector<double> shear;   ///< of the wind with height (m/s per km)
    };
    [[nodiscard]] Model model(double t_days) const;
    /// A point on a mesh: the vertices of its cell and their weights.
    [[nodiscard]] static Probe probe_on(const SurfaceMesh& mesh, const Vec3& dir);
    /// The path of a low: its place every kTrackStepDays since its birth.
    struct Track {
        double birth_days = 0.0;  ///< weather time
        double strength = 0.0;    ///< at its peak
        double turn = 1.0;
        std::vector<Vec3> places;
    };
    static constexpr double kTrackStepDays = 0.25;
    /// The lows alive at some moment from `first` to `last` (weather times).
    [[nodiscard]] std::vector<Track> tracks(const Model& now, double first, double last) const;
    [[nodiscard]] std::vector<Storm> storms_at(const std::vector<Track>& tracks, double weather_days) const;
    [[nodiscard]] Vec3 storm_wind(const std::vector<Storm>& storms, const Vec3& dir) const;
    /// How the lows change the clouds at a point: > 0 more, < 0 fewer.
    [[nodiscard]] double storm_clouds(const std::vector<Storm>& storms, const Vec3& dir) const;
    [[nodiscard]] Weather weather_of(const Model& now, const std::vector<Storm>& storms, double t_days,
                                     double weather_days) const;
    /// Weather::rain and Weather::warmth_k of these lows.
    [[nodiscard]] std::vector<double> storm_rain(const Model& now, const std::vector<Storm>& storms) const;
    [[nodiscard]] std::vector<double> storm_warmth(const std::vector<Storm>& storms, double t_days) const;
    /// The vertices' origins at a weather time, following the wind back or
    /// ahead. The season's winds are taken still meanwhile.
    [[nodiscard]] std::vector<Origins> trace_origins(const std::vector<Vec3>& wind, const std::vector<Track>& tracks,
                                                     double weather_days) const;

    CloudyClimate climate_;
    std::shared_ptr<const SurfaceMesh> mesh_;  ///< the clouds' own
    std::vector<Probe> vertex_probes_;         ///< its vertices on the climate's mesh
    std::vector<double> ground_km_;            ///< of ground_km(), at the vertices of mesh_
    CloudParams params_;
    std::uint64_t seed_ = 0;
    terrain::GradientNoise noise_;
    double frequency_ = 1.0;   ///< noise frequency on the unit sphere
    double radius_m_ = 1.0;
    std::vector<double> quantile_;  ///< sorted samples of pattern()
    double spread_ = 1.0;           ///< of the pattern (between its 16th and 84th percentiles)
};

}  // namespace sphorex::clouds
