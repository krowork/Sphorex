// Sphorex procgen — the top of the ground of a DeepTerrain from the biomes of
// a planet's climate.
//
// At each place the biome of its climate at its height (DeepClimate) puts a
// layer of its own at the top of the ground, over a layer of soil or sand:
//
//    biome              top            under, deep
//    ice (sheet)        ice            ice, 4 m
//    ice                snow           snow, 1 m
//    tundra             tundra         soil, 0.5 m
//    cold steppe        dry grass      soil, 1 m
//    taiga              taiga floor    soil, 1 m
//    cold desert        sand           sand, 1 m
//    grassland          grass          soil, 2 m
//    temperate forest   forest floor   soil, 2 m
//    desert             sand           sand, 4 m
//    savanna            dry grass      soil, 1.5 m
//    tropical forest    jungle floor   soil, 3 m
//
// By the sea, up to kBeachM over it, there are beaches of sand where it
// thaws; under it, sand down to kShallowSeaM and silt deeper.
#pragma once

#include "sphorex/procgen/deep_climate.hpp"
#include "sphorex/terrain/deep_terrain.hpp"

#include <memory>
#include <string>

namespace sphorex::procgen {

class BiomeSurface : public terrain::DeepSurface {
public:
    static constexpr double kBeachM = 2.0;
    static constexpr double kShallowSeaM = 40.0;
    static constexpr double kMaxUnderM = 4.0;

    /// Throws std::invalid_argument for a null climate.
    explicit BiomeSurface(std::shared_ptr<const DeepClimate> climate);

    [[nodiscard]] const DeepClimate& climate() const noexcept { return *climate_; }

    [[nodiscard]] terrain::GroundLayers layers(const Vec3& dir, double elevation_m) const override;
    [[nodiscard]] double max_under_m() const override { return kMaxUnderM; }
    [[nodiscard]] std::string name() const override { return "biomes 1"; }

    /// The layers of a place on land of this climate, `elevation_m` over the
    /// sea (the table above, and the beaches).
    [[nodiscard]] static terrain::GroundLayers of_land(const surface::BiomeClimate& climate, double elevation_m);
    /// Those of the sea floor, `depth_m` under the sea level.
    [[nodiscard]] static terrain::GroundLayers of_sea_floor(double depth_m);

private:
    std::shared_ptr<const DeepClimate> climate_;
};

}  // namespace sphorex::procgen
