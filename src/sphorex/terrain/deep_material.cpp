#include "sphorex/terrain/deep_material.hpp"

namespace sphorex::terrain {

const char* to_string(DeepMaterial material) {
    switch (material) {
        case DeepMaterial::Air: return "air";
        case DeepMaterial::Water: return "water";
        case DeepMaterial::Rock: return "rock";
        case DeepMaterial::Soil: return "soil";
        case DeepMaterial::Sand: return "sand";
        case DeepMaterial::Grass: return "grass";
        case DeepMaterial::DryGrass: return "dry grass";
        case DeepMaterial::Forest: return "forest floor";
        case DeepMaterial::Jungle: return "jungle floor";
        case DeepMaterial::Taiga: return "taiga floor";
        case DeepMaterial::Tundra: return "tundra";
        case DeepMaterial::Snow: return "snow";
        case DeepMaterial::Ice: return "ice";
        case DeepMaterial::Silt: return "silt";
        case DeepMaterial::Bark: return "bark";
        case DeepMaterial::PaleBark: return "pale bark";
        case DeepMaterial::Leaves: return "leaves";
        case DeepMaterial::JungleLeaves: return "jungle leaves";
        case DeepMaterial::DryLeaves: return "dry leaves";
        case DeepMaterial::Needles: return "needles";
        case DeepMaterial::Shrub: return "shrub";
        case DeepMaterial::Cactus: return "cactus";
        case DeepMaterial::Moss: return "moss";
        case DeepMaterial::Sandstone: return "sandstone";
        case DeepMaterial::Clay: return "clay";
        case DeepMaterial::GiantLeaves: return "giant tree leaves";
        case DeepMaterial::PalmLeaves: return "palm leaves";
        case DeepMaterial::BirchLeaves: return "birch leaves";
        case DeepMaterial::BaobabLeaves: return "baobab leaves";
        case DeepMaterial::BushLeaves: return "bush leaves";
        case DeepMaterial::BanyanLeaves: return "banyan leaves";
        case DeepMaterial::Blossom: return "blossom";
        case DeepMaterial::CecropiaLeaves: return "cecropia leaves";
        case DeepMaterial::FernFronds: return "fern fronds";
        case DeepMaterial::BeechLeaves: return "beech leaves";
        case DeepMaterial::PoplarLeaves: return "poplar leaves";
        case DeepMaterial::PineNeedles: return "pine needles";
        case DeepMaterial::LarchNeedles: return "larch needles";
        case DeepMaterial::OliveLeaves: return "olive leaves";
        case DeepMaterial::WillowLeaves: return "willow leaves";
        case DeepMaterial::MangroveLeaves: return "mangrove leaves";
        case DeepMaterial::MountainPineNeedles: return "mountain pine needles";
        case DeepMaterial::SeaIce: return "sea ice";
    }
    return is_own_material(material) ? "own" : "unknown";
}

ContentKinds deep_material_kinds(bool cut_foliage) noexcept {
    ContentKinds kinds;
    kinds.fill(ContentKind::Opaque);
    kinds[static_cast<std::uint8_t>(DeepMaterial::Air)] = ContentKind::Empty;
    kinds[static_cast<std::uint8_t>(DeepMaterial::Water)] = ContentKind::Translucent;
    for (std::size_t m = 0; cut_foliage && m < kDeepMaterialCount; ++m) {
        if (is_foliage(static_cast<DeepMaterial>(m))) kinds[m] = ContentKind::Cutout;
    }
    return kinds;
}

}  // namespace sphorex::terrain
