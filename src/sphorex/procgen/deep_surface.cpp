#include "sphorex/procgen/deep_surface.hpp"

#include <stdexcept>

namespace sphorex::procgen {

using terrain::DeepMaterial;
using terrain::GroundLayers;

BiomeSurface::BiomeSurface(std::shared_ptr<const DeepClimate> climate) : climate_(std::move(climate)) {
    if (!climate_) throw std::invalid_argument("BiomeSurface: no climate");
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

GroundLayers BiomeSurface::layers(const Vec3& dir, double elevation_m) const {
    if (elevation_m < 0.0) return of_sea_floor(-elevation_m);
    return of_land(climate_->climate_at(dir, elevation_m), elevation_m);
}

}  // namespace sphorex::procgen
