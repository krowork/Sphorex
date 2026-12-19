// CloudGenera: the genera of the clouds, their heights, depths and rain, and
// how they shade and warm the climate.
#include "sphorex/clouds/cloud_genera.hpp"
#include "detail.hpp"
#include "../parallel.hpp"

#include <algorithm>
#include <cmath>

namespace sphorex::clouds {

namespace {

constexpr detail::Require require{"clouds"};

}  // namespace

CloudGenera::CloudGenera(const CloudParams& params, double vapor_per_k, double lapse_rate_k_per_km)
    : params_(params), vapor_per_k_(vapor_per_k), lapse_rate_k_per_km_(lapse_rate_k_per_km) {
    require(params.scale_km > 0.0, "scale_km must be positive");
    require(params.octaves >= 1 && params.octaves <= 12, "octaves must be in [1, 12]");
    require(params.lifetime_hours > 0.0, "lifetime_hours must be positive");
    require(params.softness > 0.0 && params.softness <= 1.0, "softness must be in (0, 1]");
    require(params.water_content_g_m3 > 0.0, "water_content_g_m3 must be positive");
    require(params.lowest_base_km >= 0.0, "lowest_base_km must not be negative");
    require(params.base_relief_km >= 0.0, "base_relief_km must not be negative");
    require(params.cloud_km >= 0.0, "cloud_km must not be negative");
    require(params.tropopause_km > 0.0, "tropopause_km must be positive");
    require(params.rain_from_mm_day >= 0.0, "rain_from_mm_day must not be negative");
    require(params.storms >= 0 && params.storms <= 40, "storms must be in [0, 40]");
    require(params.storm_radius_km > 0.0, "storm_radius_km must be positive");
    require(params.storm_wind_ms >= 0.0, "storm_wind_ms must not be negative");
    require(params.storm_days > 0.0, "storm_days must be positive");
    require(params.storm_air_hours >= 0.0, "storm_air_hours must not be negative");
    require(params.high_depth_km >= 0.0, "high_depth_km must not be negative");
    require(params.genus_feedback >= 0.0 && params.genus_feedback <= 1.0, "genus_feedback must be in [0, 1]");
}

namespace {

/// The climate, once it is known to hold its models.
const climate::SurfaceClimate& checked(const climate::SurfaceClimate& climate) {
    require(static_cast<bool>(climate), "no climate");
    return climate;
}

}  // namespace

CloudGenera::CloudGenera(const CloudParams& params, const climate::SurfaceClimate& climate)
    : CloudGenera(params, checked(climate).precipitation().params().vapor_per_k,
                  checked(climate).map().params().lapse_rate_k_per_km) {}

double CloudGenera::small_share(CloudGenus genus) {
    switch (genus) {
        case CloudGenus::Cirrus: return 0.35;
        case CloudGenus::Cirrocumulus: return 0.45;
        case CloudGenus::Altocumulus: return 0.55;
        case CloudGenus::Stratocumulus: return 0.6;
        case CloudGenus::Cumulus: return 0.4;
        case CloudGenus::Cumulonimbus: return 0.7;
        default: return 1.0;
    }
}

bool CloudGenera::is_sheet(CloudGenus genus) {
    return genus == CloudGenus::Stratus || genus == CloudGenus::Nimbostratus || genus == CloudGenus::Altostratus ||
           genus == CloudGenus::Cirrostratus;
}

double CloudGenera::cloud_base_km(const CloudSample& sample) const {
    // The gap to the dew point, from W*(T) = W0·exp(a·T): W = W*(T_dew).
    const double a = vapor_per_k_;
    if (a <= 0.0) return params_.lowest_base_km;  // saturation does not change with the temperature
    const double humidity = std::clamp(sample.surface_humidity, 0.01, 1.0);
    return params_.lowest_base_km + kCondensationKmPerK * (-std::log(humidity) / a);
}

double CloudGenera::local_base_km(const CloudSample& sample) const {
    // The cores of the systems lie a little lower; each single cloud is
    // higher or lower than its neighbours.
    const double thickness = std::clamp(sample.thickness, 0.0, 2.0);
    const double shift = std::clamp(sample.base_shift, -1.0, 1.0);
    return std::max(0.0, cloud_base_km(sample) + params_.base_relief_km * (0.5 * (1.0 - thickness) + shift));
}

double CloudGenera::dome(double thickness, double puff) const {
    if (params_.cloud_km <= 0.0) return thickness;
    // Both spread evenly over 0 … 2: the mean of the root of their product is
    // 8/9, and its most is 2.25 times that.
    return std::sqrt(std::max(0.0, thickness * puff)) * (9.0 / 8.0);
}

double CloudGenera::typical_depth_km(CloudGenus genus) {
    switch (genus) {
        case CloudGenus::Stratus: return 0.5;
        case CloudGenus::Stratocumulus: return 0.8;
        case CloudGenus::Altocumulus: return 0.8;
        case CloudGenus::Cumulus: return 1.5;
        case CloudGenus::Altostratus: return 2.0;
        case CloudGenus::Nimbostratus: return 3.5;
        case CloudGenus::Cumulonimbus: return 10.0;
        case CloudGenus::Cirrus: return 1.0;
        case CloudGenus::Cirrocumulus: return 0.5;
        case CloudGenus::Cirrostratus: return 1.0;
        default: return 1.0;
    }
}

double CloudGenera::body_depth_km(const CloudSample& sample) const {
    // Their water sets their genus, but what makes a cloud deeper is how its
    // air rises: the layers are thin, the heaps grow. Around its genus'
    // typical depth a cloud is as deep as the square root of its water's
    // depth: four times the water, twice the depth, so that each keeps
    // its dome and the clouds of a genus are still of many depths.
    const double depth = std::max(0.0, cloud_depth_km(sample));
    if (params_.cloud_km <= 0.0) return depth;  // whole systems, as their water says
    const double typical = typical_depth_km(genus(sample));
    return typical * std::sqrt(depth / typical);
}

double CloudGenera::top_limit_km(const CloudSample& sample) const {
    const double most = params_.cloud_km > 0.0 ? 2.25 : 2.0;  // dome() at its most
    const double strength = std::clamp(dome(sample.thickness, sample.puff) / most, 0.0, 1.0);
    return params_.tropopause_km * (1.0 - kTopSpread * (1.0 - strength));
}

double CloudGenera::top_km(const CloudSample& sample, double base_km) const {
    // A smooth minimum: the free top up to kTopSoftKm under the limit; past
    // that, k²/(k + past) under it, which goes on with the same slope and
    // only nears the limit as the free top rises further.
    const double limit = top_limit_km(sample);
    const double free_top = base_km + body_depth_km(sample);
    const double past = free_top - (limit - kTopSoftKm);
    if (past <= 0.0) return free_top;
    return limit - kTopSoftKm * kTopSoftKm / (kTopSoftKm + past);
}

double CloudGenera::cloud_depth_km(const CloudSample& sample) const {
    // The water of the sky gathered under the share of it the clouds cover.
    const double in_cloud_mm = std::max(0.0, sample.cloud_water_mm) / std::max(sample.cell_cover, 0.05);
    return std::clamp(sample.cover, 0.0, 1.0) * dome(sample.thickness, sample.puff) * in_cloud_mm /
           params_.water_content_g_m3;
}

double CloudGenera::local_rain_mm_day(const CloudSample& sample) const {
    // The thickness is spread evenly over 0 … 2 in the clouds, so the mean of
    // its square is 4/3 there.
    const double core = 0.75 * sample.thickness * sample.thickness * std::clamp(sample.cover, 0.0, 1.0);
    return std::max(0.0, sample.rain_mm_day) * core / std::max(sample.cell_cover, 0.05);
}

double CloudGenera::instability(const CloudSample& sample) const {
    return (sample.temperature_c - kUnstableFromC) / kUnstableK + sample.ascent_ms / kUnstableAscentMs -
           sample.warmth_k / kUnstableK;
}

CloudGenus CloudGenera::genus(const CloudSample& s) const {
    if (s.cover <= 0.0) return CloudGenus::None;
    const double base = cloud_base_km(s);
    const double depth = cloud_depth_km(s);
    const double base_c = s.temperature_c + s.warmth_k - lapse_rate_k_per_km_ * base;
    const bool heaps = instability(s) > 0.0;
    const bool layer = s.cell_cover >= kLayerCover;
    const double rain = local_rain_mm_day(s);
    // Ice: high, or thin and cold.
    if (base >= kHighBaseKm || (depth < kThinKm && base_c <= kIceC)) {
        return layer ? CloudGenus::Cirrostratus : heaps ? CloudGenus::Cirrocumulus : CloudGenus::Cirrus;
    }
    // Towers, from low bases.
    if (depth >= kDeepKm && base < kMiddleBaseKm) {
        if (heaps) return rain >= kStormRainMmDay ? CloudGenus::Cumulonimbus : CloudGenus::Cumulus;
        return rain >= kRainingMmDay ? CloudGenus::Nimbostratus : CloudGenus::Altostratus;
    }
    if (base >= kMiddleBaseKm || depth >= kDeepKm) {
        return s.cell_cover >= kSheetCover ? CloudGenus::Altostratus : CloudGenus::Altocumulus;
    }
    if (heaps) return CloudGenus::Cumulus;
    return layer && base < params_.lowest_base_km + kStratusBaseKm ? CloudGenus::Stratus : CloudGenus::Stratocumulus;
}

double CloudGenera::anvil(const CloudSample& s) const {
    return std::clamp(instability(s), 0.0, 1.0) * std::clamp(s.rain_mm_day / kAnvilRainMmDay, 0.0, 1.0);
}

double CloudGenera::high_cell_cover(const CloudSample& s) const {
    if (params_.high_depth_km <= 0.0) return 0.0;
    const double front = kFrontCover * std::clamp(s.warmth_k / kFrontWarmthK, 0.0, 1.0);
    const double anvils = kAnvilCover * anvil(s);
    const double damp = kDampCover * std::clamp(s.humidity, 0.0, 1.0);
    // The storms lift their air slowly up to the ice, less where the
    // season's mean air sinks.
    const double lift = s.storm_ascent_ms + std::min(0.0, s.ascent_ms);
    const double lifted = kLiftedCover * std::clamp(lift / kLiftedAscentMs, 0.0, 1.0);
    return 1.0 - (1.0 - front) * (1.0 - anvils) * (1.0 - damp) * (1.0 - lifted);
}

double CloudGenera::high_base_km(const CloudSample& s) const {
    // The air cools with height from that of the ground around it.
    const double lapse = lapse_rate_k_per_km_;
    const double cold_km = lapse > 0.0 ? (s.temperature_c + s.warmth_k - kIceC) / lapse : kHighBaseKm;
    return std::max(kHighBaseKm, cold_km);
}

double CloudGenera::high_depth_km(const CloudSample& s) const {
    return params_.high_depth_km * std::clamp(s.high_cover, 0.0, 1.0) * dome(s.high_thickness, s.high_puff) *
           (1.0 + (kAnvilDepth - 1.0) * anvil(s));
}

CloudGenus CloudGenera::high_genus(const CloudSample& s) const {
    if (s.high_cover <= 0.0) return CloudGenus::None;
    if (s.high_cell_cover >= kLayerCover) return CloudGenus::Cirrostratus;
    if (instability(s) > 0.0 && anvil(s) < 0.25) return CloudGenus::Cirrocumulus;
    return CloudGenus::Cirrus;
}

CloudRadiation radiation(CloudGenus genus) {
    // Against the climate's mean deck: the low layers' tops are nearly as
    // warm as the ground, the ice's cold; thick clouds are brighter. Scaled
    // so that the genera of an Earth-like planet, with their high clouds,
    // shade and warm about as much as its cover of mean decks would: the
    // climate's calibration (cloud_reference_cover) holds.
    switch (genus) {
        case CloudGenus::Cirrus: return {0.25, 1.1};
        case CloudGenus::Cirrocumulus: return {0.35, 0.95};
        case CloudGenus::Cirrostratus: return {0.45, 1.15};
        case CloudGenus::Altocumulus: return {0.75, 0.65};
        case CloudGenus::Altostratus: return {1.0, 0.9};
        case CloudGenus::Nimbostratus: return {1.35, 1.05};
        case CloudGenus::Stratocumulus: return {1.0, 0.3};
        case CloudGenus::Stratus: return {1.05, 0.2};
        case CloudGenus::Cumulus: return {0.8, 0.33};
        case CloudGenus::Cumulonimbus: return {1.5, 1.55};
        default: return {0.0, 0.0};
    }
}

CloudSample CloudGenera::mean_sample(const climate::SurfaceClimate& climate, int k, MeshCellIndex i) const {
    const climate::Precipitation& pr = climate.precipitation();
    const climate::ClimateMap& map = climate.map();
    CloudSample s;
    s.cover = 1.0;
    s.thickness = 1.0;
    s.cell_cover = pr.cloud_cover().sample(k, i);
    s.rain_mm_day = pr.precipitation().sample(k, i);
    s.cloud_water_mm = pr.cloud_water().sample(k, i);
    s.humidity = pr.humidity().sample(k, i);
    s.surface_humidity = pr.surface_humidity().sample(k, i);
    const double f = map.land_fraction(i);
    s.temperature_c = f * map.land_surface_sample(k, i) + (1.0 - f) * map.sea().sample(k, i);
    s.ascent_ms = pr.ascent().sample(k, i);
    s.storm_ascent_ms = pr.storm_ascent().sample(k, i);
    s.high_cell_cover = high_cell_cover(s);
    s.high_cover = 1.0;
    return s;
}

CloudGenera::RadiativeCover CloudGenera::radiative_cover(const climate::SurfaceClimate& climate) const {
    const climate::Precipitation& pr = climate.precipitation();
    const std::size_t cells = climate.map().cell_count();
    const int steps = climate.map().samples_per_year();
    const double mix = params_.genus_feedback;
    const double albedo = climate.map().params().cloud_albedo;
    RadiativeCover out{{steps, cells, climate.map().year_days(), climate::SampleKind::Mean},
                       {steps, cells, climate.map().year_days(), climate::SampleKind::Mean}};
    detail::in_parallel(out.shade.samples().size(), [&](const detail::Part& part) {
        for (std::size_t j = part.first(); j < part.last(); ++j) {
            const int k = static_cast<int>(j / cells);
            const MeshCellIndex i{j % cells};
            const double cover = std::clamp(pr.cloud_cover().sample(k, i), 0.0, 1.0);
            double shade = cover, warm = cover;
            if (mix > 0.0) {
                const CloudSample s = mean_sample(climate, k, i);
                const CloudRadiation low = radiation(cover > 0.0 ? genus(s) : CloudGenus::None);
                const CloudRadiation high = radiation(high_genus(s));
                const double h = std::clamp(s.high_cell_cover, 0.0, 1.0);
                // The high clouds shade what the others let through, and over
                // them hold back what their colder tops add.
                const double genera_shade = cover * low.shade + h * high.shade * (1.0 - albedo * cover * low.shade);
                const double genera_warm =
                    cover * low.greenhouse + h * (high.greenhouse - cover * std::min(low.greenhouse, high.greenhouse));
                shade = (1.0 - mix) * cover + mix * genera_shade;
                warm = (1.0 - mix) * cover + mix * genera_warm;
            }
            out.shade.sample(k, i) = shade;
            out.greenhouse.sample(k, i) = warm;
        }
    });
    return out;
}

const char* to_string(CloudGenus genus) {
    static constexpr const char* kNames[kCloudGenusCount] = {
        "none",        "cirrus",       "cirrocumulus",  "cirrostratus", "altocumulus", "altostratus",
        "nimbostratus", "stratocumulus", "stratus",     "cumulus",      "cumulonimbus"};
    return kNames[static_cast<std::size_t>(genus)];
}

const char* abbreviation(CloudGenus genus) {
    static constexpr const char* kNames[kCloudGenusCount] = {"-",  "Ci", "Cc", "Cs", "Ac", "As",
                                                             "Ns", "Sc", "St", "Cu", "Cb"};
    return kNames[static_cast<std::size_t>(genus)];
}

}  // namespace sphorex::clouds
