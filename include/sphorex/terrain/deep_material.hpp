// Sphorex terrain — what the cells of a DeepTerrain hold, and what the top of
// its ground is made of.
#pragma once

#include "sphorex/deep_mesh.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace sphorex::terrain {

/// What a cell of a DeepTerrain holds (ChunkCells' bytes). The first three
/// are the bulk of the ball; those to Silt lie over the rock at the top of the
/// ground (DeepSurface), and the rest stand on it. The numbers are kept in the edits: new ones go last,
/// and never from kFirstOwnMaterial on, which are for who uses the library (own_material()).
enum class DeepMaterial : std::uint8_t {
    Air,
    Water,
    Rock,
    Soil,      ///< under the plants
    Sand,      ///< beaches, deserts, shallow sea floors
    Grass,     ///< grasslands
    DryGrass,  ///< savannas and steppes
    Forest,    ///< the floor of a temperate forest
    Jungle,    ///< the floor of a tropical forest
    Taiga,     ///< the floor of a cold forest
    Tundra,    ///< moss and low shrubs
    Snow,      ///< where it never thaws
    Ice,       ///< ice sheets
    Silt,      ///< deep sea floors
    // What stands on the ground (procgen/ground_pieces.hpp).
    Bark,         ///< trunks and branches
    PaleBark,     ///< of birches and the giants of the tropics
    Leaves,       ///< of oaks
    JungleLeaves, ///< of the trees of the tropical forest
    DryLeaves,    ///< of acacias and dry bushes
    Needles,      ///< of spruces
    Shrub,        ///< low woody plants
    Cactus,       ///< their stems
    Moss,         ///< over stones and logs
    Sandstone,    ///< of arches and spires
    Clay,         ///< of termites' mounds
    GiantLeaves,  ///< of the giants of the tropics
    PalmLeaves,
    BirchLeaves,
    BaobabLeaves,
    BushLeaves,
    BanyanLeaves,
    Blossom,      ///< of the flowering trees of the tropics
    CecropiaLeaves,
    FernFronds,   ///< of tree ferns
    BeechLeaves,
    PoplarLeaves,
    PineNeedles,
    LarchNeedles,
    OliveLeaves,
    WillowLeaves,
    MangroveLeaves,
    MountainPineNeedles,
    SeaIce,       ///< of the frozen sea (sea_ice.hpp)
    // What the rock under the ground is (deep_geology.hpp).
    Limestone,    ///< of old sea floors and reefs
    Shale,        ///< of mud
    Slate,        ///< shale, pressed
    Schist,       ///< and pressed more
    Gneiss,       ///< banded: of the old basement
    Marble,       ///< limestone, pressed and heated
    Granite,      ///< of plutons
    Gabbro,       ///< of the lower crust
    Basalt,       ///< lava of the ocean floors, hotspots and rifts
    Andesite,     ///< lava of the volcanic arcs
    Tuff,         ///< volcanic ash
    Peridotite,   ///< of the mantle
    Coal,         ///< in seams under shales
    RockSalt,     ///< beds of dried seas
    IronOre,
    CopperOre,
    GoldOre,
    Quartz,       ///< of veins: glass, silicon
    // What industry digs for besides.
    TinOre,       ///< cassiterite, in granite: bronze, solder
    LeadOre,      ///< galena, in limestone: batteries
    ZincOre,      ///< sphalerite: galvanised steel, brass
    SilverOre,    ///< in lavas: contacts, solar cells
    Bauxite,      ///< aluminium
    NickelOre,    ///< in gabbro and peridotite: stainless steel, batteries
    Chromite,     ///< chromium, in the same: stainless steel
    PlatinumOre,  ///< in gabbro: catalysts
    TitaniumOre,  ///< ilmenite: alloys, pigments
    ManganeseOre, ///< steel, batteries
    TungstenOre,  ///< by granites: tools
    UraniumOre,   ///< in granite and sandstone: nuclear power
    LithiumOre,   ///< spodumene, in granite: batteries
    CobaltOre,    ///< batteries, superalloys
    RareEarthOre, ///< in rifts: magnets, lasers
    Sulfur,       ///< of volcanoes and salt: acids
    Phosphate,    ///< of old sea floors: fertilisers
    Graphite,     ///< in schist and marble: electrodes
    Gypsum,       ///< beds of dried seas: plaster, cement
    // Of more trees: at the end, as edits are kept by number.
    CypressNeedles,
    StonePineNeedles,
    SequoiaNeedles,
    DragonTreeLeaves,
};
inline constexpr std::size_t kDeepMaterialCount = 84;
static_assert(kDeepMaterialCount <= kShelteredContents);  // for the snow to be kept off them
/// "own" for those of own_material().
[[nodiscard]] const char* to_string(DeepMaterial material);

/// Is it of leaves or needles, with gaps between them?
[[nodiscard]] constexpr bool is_foliage(DeepMaterial material) noexcept {
    return (material >= DeepMaterial::Leaves && material <= DeepMaterial::Shrub) ||
           (material >= DeepMaterial::GiantLeaves && material <= DeepMaterial::MountainPineNeedles) ||
           (material >= DeepMaterial::CypressNeedles && material <= DeepMaterial::DragonTreeLeaves);
}

/// Is it of what grows on the ground: leaves, trunks, cactuses?
[[nodiscard]] constexpr bool grows(DeepMaterial material) noexcept {
    return is_foliage(material) || material == DeepMaterial::Bark || material == DeepMaterial::PaleBark ||
           material == DeepMaterial::Cactus;
}

/// Is it stone, or a mineral in it?
[[nodiscard]] constexpr bool is_rock(DeepMaterial material) noexcept {
    return material == DeepMaterial::Rock || material == DeepMaterial::Sandstone ||
           (material >= DeepMaterial::Limestone && material <= DeepMaterial::Gypsum);
}

/// The materials from this number on are never the library's: a DeepSurface, a
/// DeepCover or an edit can put them in cells for whatever they stand for.
/// They are solid and opaque (deep_material_kinds()).
inline constexpr std::uint8_t kFirstOwnMaterial = 128;
inline constexpr std::size_t kOwnMaterialCount = 128;
static_assert(kDeepMaterialCount <= kFirstOwnMaterial);
/// The n-th of them, from 0. Throws std::invalid_argument from
/// kOwnMaterialCount on.
[[nodiscard]] constexpr DeepMaterial own_material(std::size_t n) {
    if (n >= kOwnMaterialCount) throw std::invalid_argument("own_material: only 128 materials of one's own");
    return static_cast<DeepMaterial>(kFirstOwnMaterial + n);
}
[[nodiscard]] constexpr bool is_own_material(DeepMaterial material) noexcept {
    return static_cast<std::uint8_t>(material) >= kFirstOwnMaterial;
}

/// What lies over the rock at the top of a place's ground. Its Rock is, in a
/// terrain with a geology, whichever the place has (DeepGeology).
struct GroundLayers {
    /// The topmost cell of ground of each column, at every level: as the
    /// cells grow coarser, the ground keeps its colour.
    DeepMaterial top = DeepMaterial::Rock;
    /// Under it, this deep (m), then rock.
    DeepMaterial under = DeepMaterial::Rock;
    double under_m = 0.0;

    friend bool operator==(const GroundLayers&, const GroundLayers&) = default;
};

/// What the top of the ground is made of, place by place: from the climate
/// and the biomes in procgen (biome_surface()), or anything else. Its
/// functions may be called from several threads.
class DeepSurface {
public:
    virtual ~DeepSurface() = default;
    /// At a unit direction whose ground is `elevation_m` over the sea level
    /// (under 0: the sea floor) and faces `normal` (a unit vector; `dir` for
    /// level ground).
    [[nodiscard]] virtual GroundLayers layers(const Vec3& dir, double elevation_m, const Vec3& normal) const = 0;
    /// The most under_m that layers() gives, for the bounds of the chunks:
    /// a chunk is all rock only under the skin, and the layers are asked
    /// for only where a cell lies within it, so a surface costs some 7% more
    /// (8.7 ms a chunk with its halo, against 8.2).
    [[nodiscard]] virtual double max_under_m() const = 0;
    /// What it is and from what, in a line, for DeepEdits' ball.info: edits
    /// made over one surface are not for another.
    [[nodiscard]] virtual std::string name() const = 0;
};

/// What each DeepMaterial is to the eye: air empty, water translucent, the
/// rest (and any other byte) opaque.
[[nodiscard]] ContentKinds deep_material_kinds() noexcept;

/// How heavy a material is and what it takes to break it, for what falls
/// (cell_fall.hpp).
struct Matter {
    /// t/m³, or against water's, as it lies: with the gaps of a crown's leaves.
    double density = 0.0;
    /// The most it bears, bent, before it breaks (MPa): its modulus of rupture.
    /// Times the section modulus of where it breaks (m³), the moment that takes
    /// (MN·m).
    double strength = 0.0;
    /// How far it bends before it does (radians), for something some times
    /// longer than thick: wood far more than stone, which is brittle. The
    /// moment by this is what a blow must have.
    double bend = 0.0;
    /// The most it bears, pressed, before it is crushed (MPa): stone some ten
    /// times what it does bent, wood less than half.
    double crush = 0.0;

    friend bool operator==(const Matter&, const Matter&) = default;
};
/// The matter of each content.
using Matters = std::array<Matter, 256>;

/// That of each DeepMaterial, round figures of the real ones: of green wood,
/// sound stone and moist earth. Those of
/// own_material(), and any other byte, are as rock: change them for others.
[[nodiscard]] Matters deep_material_matters() noexcept;

}  // namespace sphorex::terrain
