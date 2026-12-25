#include "sphorex/procgen/deep_surface.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace sphorex::procgen {

using terrain::DeepMaterial;
using terrain::GroundLayers;

namespace {

/// How much the snow starts higher where the ground faces the sun the most
/// (45° down to the equator, at 45° of latitude), and lower where it faces
/// away (m).
constexpr double kSunnyM = 350.0;
/// The waves of where it starts: how long, and how high at most, about (m).
struct Wave {
    double length_m, height_m;
};
constexpr std::array<Wave, 5> kWaves{{{3'000.0, 180.0}, {900.0, 120.0}, {280.0, 70.0}, {90.0, 35.0}, {30.0, 15.0}}};
/// It stays on slopes up to this steep (the cosine of 52°), more or less.
constexpr double kHoldsCos = 0.616;
constexpr double kHoldsUneven = 0.09;
constexpr double kHoldsWaveM = 60.0;

}  // namespace

BiomeSurface::BiomeSurface(std::shared_ptr<const DeepClimate> climate, double planet_radius_m)
    : climate_(std::move(climate)), radius_m_(planet_radius_m) {
    if (!climate_) throw std::invalid_argument("BiomeSurface: no climate");
    if (!(planet_radius_m > 0.0)) throw std::invalid_argument("BiomeSurface: the planet's radius must be > 0");
}

GroundLayers BiomeSurface::of_sea_floor(double depth_m) {
    if (depth_m < kShallowSeaM) return {DeepMaterial::Sand, DeepMaterial::Sand, 1.0};
    return {DeepMaterial::Silt, DeepMaterial::Silt, 2.0};
}

GroundLayers BiomeSurface::of_land(const surface::BiomeClimate& climate, double elevation_m) {
    using surface::Biome;
    const Biome biome = surface::classify_biome(climate);
    if (elevation_m < kBeachM && biome != Biome::Ice && biome != Biome::Tundra) {
        return {DeepMaterial::Sand, DeepMaterial::Sand, 2.0};
    }
    switch (biome) {
        case Biome::Ice:
            return climate.ice_sheet ? GroundLayers{DeepMaterial::Ice, DeepMaterial::Ice, 4.0}
                                     : GroundLayers{DeepMaterial::Snow, DeepMaterial::Snow, 1.0};
        case Biome::Tundra: return {DeepMaterial::Tundra, DeepMaterial::Soil, 0.5};
        case Biome::ColdSteppe: return {DeepMaterial::DryGrass, DeepMaterial::Soil, 1.0};
        case Biome::Taiga: return {DeepMaterial::Taiga, DeepMaterial::Soil, 1.0};
        case Biome::ColdDesert: return {DeepMaterial::Sand, DeepMaterial::Sand, 1.0};
        case Biome::Grassland: return {DeepMaterial::Grass, DeepMaterial::Soil, 2.0};
        case Biome::TemperateForest: return {DeepMaterial::Forest, DeepMaterial::Soil, 2.0};
        case Biome::Desert: return {DeepMaterial::Sand, DeepMaterial::Sand, 4.0};
        case Biome::Savanna: return {DeepMaterial::DryGrass, DeepMaterial::Soil, 1.5};
        case Biome::TropicalForest: return {DeepMaterial::Jungle, DeepMaterial::Soil, 3.0};
        case Biome::Sea: break;
    }
    return {};
}

double BiomeSurface::snow_rise_m(const Vec3& dir, const Vec3& normal) const {
    // Of nothing is it known before the last wave.
    return rise_against(dir, normal, std::numeric_limits<double>::quiet_NaN());
}

double BiomeSurface::rise_against(const Vec3& dir, const Vec3& normal, double than) const {
    // How far it leans to the equator, by how much lower the sun is there
    // than overhead: nothing at the equator, nor at the poles.
    const double north = normal.z - dir.z * dot(normal, dir);  // times the cosine of the latitude
    double rise = -kSunnyM * 2.0 * std::numbers::sqrt2 * dir.z * north;
    double shift = 0.0;
    double left = 0.0;  // the most the waves to come may change it by
    for (const Wave& wave : kWaves) left += wave.height_m * terrain::kNoiseBound;
    for (const Wave& wave : kWaves) {
        if (std::abs(rise - than) > left) break;
        left -= wave.height_m * terrain::kNoiseBound;
        shift += 19.7;  // not all of them 0 at one place
        rise += wave.height_m * noise_(dir * (radius_m_ / wave.length_m) + Vec3{shift, -shift, 0.5 * shift});
    }
    return std::clamp(rise, -kMostSnowRiseM, kMostSnowRiseM);
}

bool BiomeSurface::holds_snow(const Vec3& dir, const Vec3& normal) const {
    const double level = dot(normal, dir);
    if (std::abs(level - kHoldsCos) > kHoldsUneven * terrain::kNoiseBound) return level > kHoldsCos;
    return level > kHoldsCos + kHoldsUneven * noise_(dir * (radius_m_ / kHoldsWaveM) + Vec3{-8.3, 14.1, 3.7});
}

GroundLayers BiomeSurface::layers(const Vec3& dir, double elevation_m, const Vec3& normal) const {
    if (elevation_m < 0.0) return of_sea_floor(-elevation_m);
    const surface::BiomeClimate climate = climate_->climate_at(dir, elevation_m);
    const GroundLayers by_climate = of_land(climate, elevation_m);
    const double lapse = climate_->lapse_rate_k_per_km();
    if (climate.ice_sheet || !(lapse > 0.0)) return by_climate;
    // How far over where the climate has the snow start.
    const double over = (surface::Biomes::kIceWarmestC - climate.warmest_c) * 1000.0 / lapse;
    if (over < -kMostSnowRiseM) return by_climate;
    if (over <= kMostSnowRiseM && over < rise_against(dir, normal, over)) {
        if (by_climate.top != DeepMaterial::Snow) return by_climate;
        return {DeepMaterial::Tundra, DeepMaterial::Soil, 0.5};
    }
    if (!holds_snow(dir, normal)) return {};
    return {DeepMaterial::Snow, DeepMaterial::Snow, 1.0};
}

}  // namespace sphorex::procgen
