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
        case DeepMaterial::Limestone: return "limestone";
        case DeepMaterial::Shale: return "shale";
        case DeepMaterial::Slate: return "slate";
        case DeepMaterial::Schist: return "schist";
        case DeepMaterial::Gneiss: return "gneiss";
        case DeepMaterial::Marble: return "marble";
        case DeepMaterial::Granite: return "granite";
        case DeepMaterial::Gabbro: return "gabbro";
        case DeepMaterial::Basalt: return "basalt";
        case DeepMaterial::Andesite: return "andesite";
        case DeepMaterial::Tuff: return "tuff";
        case DeepMaterial::Peridotite: return "peridotite";
        case DeepMaterial::Coal: return "coal";
        case DeepMaterial::RockSalt: return "rock salt";
        case DeepMaterial::IronOre: return "iron ore";
        case DeepMaterial::CopperOre: return "copper ore";
        case DeepMaterial::GoldOre: return "gold ore";
        case DeepMaterial::Quartz: return "quartz";
        case DeepMaterial::TinOre: return "tin ore";
        case DeepMaterial::LeadOre: return "lead ore";
        case DeepMaterial::ZincOre: return "zinc ore";
        case DeepMaterial::SilverOre: return "silver ore";
        case DeepMaterial::Bauxite: return "bauxite";
        case DeepMaterial::NickelOre: return "nickel ore";
        case DeepMaterial::Chromite: return "chromite";
        case DeepMaterial::PlatinumOre: return "platinum ore";
        case DeepMaterial::TitaniumOre: return "titanium ore";
        case DeepMaterial::ManganeseOre: return "manganese ore";
        case DeepMaterial::TungstenOre: return "tungsten ore";
        case DeepMaterial::UraniumOre: return "uranium ore";
        case DeepMaterial::LithiumOre: return "lithium ore";
        case DeepMaterial::CobaltOre: return "cobalt ore";
        case DeepMaterial::RareEarthOre: return "rare earth ore";
        case DeepMaterial::Sulfur: return "sulfur";
        case DeepMaterial::Phosphate: return "phosphate";
        case DeepMaterial::Graphite: return "graphite";
        case DeepMaterial::Gypsum: return "gypsum";
        case DeepMaterial::CypressNeedles: return "cypress needles";
        case DeepMaterial::StonePineNeedles: return "stone pine needles";
        case DeepMaterial::SequoiaNeedles: return "sequoia needles";
        case DeepMaterial::DragonTreeLeaves: return "dragon tree leaves";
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
