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
//
// The borders. By the climate alone one biome would end and the next begin at
// one height all along a mountain's side, as a line. So across a border the
// ground is of either, in patches from a kilometre down to some ten metres,
// each over as much of it as its share there (surface::biome_weights()): the
// same shares by which their plants mingle (GroundCover).
//
// The snow. By the climate alone it would start at one height all around a
// mountain, as if cut with a knife. So where it starts is moved up and down
// (snow_rise_m()): up on the slopes the sun faces, down on those it does
// not, and unevenly from place to place, in waves of kilometres down to
// tens of metres, with stray patches at its edge. Bared, the ground is as
// in the tundra. And the steepest slopes hold no snow: there is their rock.
// All of it is by the place, not by the size of the cells, so the snow
// stays where it is as the eye nears it. The ice sheets are as they are.
#pragma once

#include "sphorex/procgen/deep_climate.hpp"
#include "sphorex/terrain/noise.hpp"
#include "sphorex/terrain/deep_terrain.hpp"

#include <memory>
#include <string>

namespace sphorex::procgen {

class BiomeSurface : public terrain::DeepSurface {
public:
    static constexpr double kBeachM = 2.0;
    static constexpr double kShallowSeaM = 40.0;
    static constexpr double kMaxUnderM = 4.0;

    /// The snow starts at most this much over or under where the climate has it.
    static constexpr double kMostSnowRiseM = 650.0;

    /// Throws std::invalid_argument for a null climate or a radius of the
    /// planet not over 0.
    explicit BiomeSurface(std::shared_ptr<const DeepClimate> climate, double planet_radius_m = 6'371'000.0);

    [[nodiscard]] const DeepClimate& climate() const noexcept { return *climate_; }

    [[nodiscard]] terrain::GroundLayers layers(const Vec3& dir, double elevation_m,
                                               const Vec3& normal) const override;
    [[nodiscard]] double max_under_m() const override { return kMaxUnderM; }
    [[nodiscard]] std::string name() const override { return "biomes 3"; }

    /// The layers of a place on land of this climate, `elevation_m` over the
    /// sea (the table above, and the beaches).
    [[nodiscard]] static terrain::GroundLayers of_land(const surface::BiomeClimate& climate, double elevation_m);
    /// Those of the sea floor, `depth_m` under the sea level.
    [[nodiscard]] static terrain::GroundLayers of_sea_floor(double depth_m);

    /// How much higher than by the climate the snow starts at a place whose
    /// ground faces `normal` (m; under 0: lower).
    [[nodiscard]] double snow_rise_m(const Vec3& dir, const Vec3& normal) const;
    /// Whether snow stays on ground that faces `normal`.
    [[nodiscard]] bool holds_snow(const Vec3& dir, const Vec3& normal) const;

    /// The biome whose ground a place on land of this climate has: that of
    /// the climate, or near a border any of those that meet there. Ice only
    /// where the climate has it.
    [[nodiscard]] surface::Biome biome_at(const Vec3& dir, const surface::BiomeClimate& climate) const;

private:
    [[nodiscard]] static terrain::GroundLayers of_biome(surface::Biome biome, bool ice_sheet, double elevation_m);
    /// snow_rise_m(), or once it is known to be over or under `than` (m),
    /// anything as much over or under it.
    [[nodiscard]] double rise_against(const Vec3& dir, const Vec3& normal, double than) const;

    std::shared_ptr<const DeepClimate> climate_;
    double radius_m_;
    terrain::GradientNoise noise_{0x5e0f};
};

}  // namespace sphorex::procgen
