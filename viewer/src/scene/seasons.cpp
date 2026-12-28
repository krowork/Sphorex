#include "scene/seasons.hpp"

#include "scene/easing.hpp"

#include <sphorex/sphere_field.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <numbers>

namespace sphorex::viewer {

namespace {
constexpr double kTau = 2.0 * std::numbers::pi;
/// Times of the year a wave is taken from.
constexpr int kSamples = 24;
}  // namespace

std::array<double, 2> year_turn(double t_days, double year_days) {
    const double turn = kTau * std::fmod(t_days / year_days, 1.0);
    return {std::cos(turn), std::sin(turn)};
}

SeasonShares season_shares(const SeasonWave& wave, double elevation_m, double lapse_k_per_km,
                           const std::array<double, 2>& turn) {
    const double mean = wave.mean_c - lapse_k_per_km * std::max(0.0, elevation_m) / 1000.0;
    const double half = std::max(std::hypot(wave.cosine, wave.sine), 1e-3);
    const double now = mean + wave.cosine * turn[0] + wave.sine * turn[1];
    const double rising = (wave.sine * turn[0] - wave.cosine * turn[1]) / half;  // −1 to 1
    const double summer_c = std::min(kSummerC, mean + kSummerSwing * half);
    const double winter_c = std::min(kWinterC, summer_c - kWinterSwing * half);
    const double warmth = (now - winter_c) / (summer_c - winter_c);
    const double seasons = smoothstep(kNoSeasonsC, kSeasonsC, half);
    const double summer = smoothstep(0.5, 1.0, warmth), winter = 1.0 - smoothstep(0.0, 0.5, warmth);
    const double between = 1.0 - summer - winter;
    const double spring = smoothstep(-0.4, 0.4, rising);
    return {seasons * between * spring, seasons * summer, seasons * between * (1.0 - spring), seasons * winter,
            1.0 - seasons};
}

double snowpack_mm(const SeasonWave& wave, double elevation_m, double lapse_k_per_km, const climate::SnowParams& snow,
                   double year_days, const std::array<double, 2>& turn) {
    // The temperature is mean + half·cos θ, θ from the warmest time; it
    // thaws for |θ| < thaw.
    const double mean = wave.mean_c - lapse_k_per_km * std::max(0.0, elevation_m) / 1000.0;
    const double half = std::max(std::hypot(wave.cosine, wave.sine), 1e-3);
    const double theta = std::atan2(wave.cosine * turn[1] - wave.sine * turn[0],
                                    wave.cosine * turn[0] + wave.sine * turn[1]);
    const double over = mean - snow.snow_temperature_c;
    const double thaw = std::acos(std::clamp(-over / half, -1.0, 1.0));
    const double days = year_days / kTau;  // per radian
    const double frost = 2.0 * (std::numbers::pi - thaw);
    const double gain = std::max(0.0, wave.rain_mm_day) * days * frost;
    if (gain <= 0.0) return 0.0;
    // Melted from the start of the thaw to θ: the integral of what is over
    // the snow temperature.
    const auto melted = [&](double to) {
        return snow.melt_mm_per_degree_day * days * (half * (std::sin(to) + std::sin(thaw)) + over * (to + thaw));
    };
    const double left = std::max(0.0, gain - melted(thaw));
    const double firn = kFirnYears * left;
    if (std::abs(theta) < thaw) return firn + std::max(0.0, gain - melted(theta));
    const double since = theta >= 0.0 ? theta - thaw : theta + kTau - thaw;
    return firn + left + (gain - left) * since / frost;
}

double snow_cover(double pack_mm) { return smoothstep(kBareMm, kWholeMm, pack_mm); }

double height_in_cell(double top_m, double cell_m, double relief_m) {
    return std::clamp(relief_m, top_m - 0.5 * cell_m, top_m + 0.5 * cell_m);
}

Vec3 SeasonMap::direction(int i, int j) {
    const double longitude = kTau * (i + 0.5) / kWidth, z = -1.0 + 2.0 * (j + 0.5) / kHeight;
    const double across = std::sqrt(1.0 - z * z);
    return {across * std::cos(longitude), across * std::sin(longitude), z};
}

SeasonWave SeasonMap::at(int i, int j) const {
    const std::size_t at = 4 * (static_cast<std::size_t>(j) * kWidth + static_cast<std::size_t>(i));
    return {texels[at], texels[at + 1], texels[at + 2], texels[at + 3]};
}

SeasonWave SeasonMap::at(const Vec3& dir) const {
    const Vec3 d = dir.normalized();
    const double x = std::atan2(d.y, d.x) / kTau * kWidth - 0.5;
    const double y = std::clamp(0.5 * (d.z + 1.0) * kHeight - 0.5, 0.0, kHeight - 1.0);
    const int i = static_cast<int>(std::floor(x)), j = std::min(static_cast<int>(y), kHeight - 2);
    SeasonWave out;
    for (int k = 0; k < 4; ++k) {
        const int right = k & 1, up = k >> 1;
        const double share = (right ? x - i : 1.0 - (x - i)) * (up ? y - j : 1.0 - (y - j));
        const SeasonWave w = at((i + right + kWidth) % kWidth, j + up);
        out.mean_c += share * w.mean_c;
        out.cosine += share * w.cosine;
        out.sine += share * w.sine;
        out.rain_mm_day += share * w.rain_mm_day;
    }
    return out;
}

SeasonMap make_season_map(const procgen::PlanetModels& models, const procgen::DeepClimate& climate) {
    const climate::ClimateMap& map = models.climate.map();
    SeasonMap out;
    out.lapse_k_per_km = climate.lapse_rate_k_per_km();
    out.year_days = map.year_days();
    out.snow = models.climate.precipitation().params().snow;
    // The wave of each column's year, by its first harmonic.
    std::vector<double> cosine(map.column_count()), sine(map.column_count());
    for (int k = 0; k < kSamples; ++k) {
        const double t = out.year_days * k / kSamples;
        const auto [c, s] = year_turn(t, out.year_days);
        for (const ColumnIndex column : map.columns()) {
            const double share = 2.0 / kSamples * map.temperature(t, column);
            cosine[column] += share * c;
            sine[column] += share * s;
        }
    }
    // Columns are the cells of the mesh of the planet's depth, as in
    // DeepClimate, whose fields share it.
    const auto mesh = std::make_shared<const SurfaceMesh>(models.climate_planet->depth());
    const SphereField cosines = SphereField::of_cells(mesh, cosine), sines = SphereField::of_cells(mesh, sine);
    const terrain::ColumnPlanet& planet = *models.climate_planet;
    const terrain::TectonicPlanet plates(models.config.tectonics);
    out.heights.reserve(std::size_t{1} * SeasonMap::kWidth * SeasonMap::kHeight);
    out.texels.reserve(std::size_t{4} * SeasonMap::kWidth * SeasonMap::kHeight);
    for (int j = 0; j < SeasonMap::kHeight; ++j) {
        for (int i = 0; i < SeasonMap::kWidth; ++i) {
            const Vec3 dir = SeasonMap::direction(i, j);
            const SphereField::Point p = cosines.locate(dir);
            const double relief_km = plates.sample(dir).elevation_km - planet.sea_level_km();
            out.heights.push_back(static_cast<float>(1000.0 * relief_km));
            // An ice sheet stands over the ground: as cold as its top.
            const double ice_km = std::max(0.0, climate.ice_m().at(p)) / 1000.0;
            out.texels.push_back(static_cast<float>(climate.mean_c().at(p) - out.lapse_k_per_km * ice_km));
            out.texels.push_back(static_cast<float>(cosines.at(p)));
            out.texels.push_back(static_cast<float>(sines.at(p)));
            out.texels.push_back(static_cast<float>(std::max(0.0, climate.precipitation_mm_day().at(p))));
        }
    }
    return out;
}

}  // namespace sphorex::viewer
