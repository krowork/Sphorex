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

Matters deep_material_matters() noexcept {
    Matters out;
    // How far each kind bends (Matter::bend).
    constexpr double kWoody = 0.05, kSoft = 0.02, kBrittle = 0.001;
    // And what they bear pressed (Matter::crush), for what they do bent, but
    // for those given it.
    const auto set = [&out](DeepMaterial material, double density, double strength, double bend, double crush = 0.0) {
        const double times = bend == kWoody ? 0.45 : bend == kSoft ? 4.0 : 10.0;
        out[static_cast<std::uint8_t>(material)] = {density, strength, bend, crush > 0.0 ? crush : times * strength};
    };
    out.fill({2.7, 12.0, kBrittle, 120.0});
    for (std::size_t m = 0; m < kDeepMaterialCount; ++m) {
        // A crown is nearly all air.
        if (is_foliage(static_cast<DeepMaterial>(m))) out[m] = {0.005, 0.0, 0.0, 0.0};
    }
    set(DeepMaterial::Air, 0.0, 0.0, 0.0);
    set(DeepMaterial::Water, 1.0, 0.0, 0.0);
    set(DeepMaterial::Rock, 2.7, 12.0, kBrittle);
    set(DeepMaterial::Soil, 1.5, 0.03, kSoft);
    set(DeepMaterial::Sand, 1.6, 0.005, kSoft);
    set(DeepMaterial::Grass, 1.4, 0.05, kSoft);
    set(DeepMaterial::DryGrass, 1.4, 0.05, kSoft);
    set(DeepMaterial::Forest, 1.3, 0.05, kSoft);
    set(DeepMaterial::Jungle, 1.3, 0.05, kSoft);
    set(DeepMaterial::Taiga, 1.2, 0.05, kSoft);
    set(DeepMaterial::Tundra, 1.2, 0.05, kSoft);
    set(DeepMaterial::Snow, 0.35, 0.1, kBrittle, 0.3);
    set(DeepMaterial::Ice, 0.92, 1.7, kBrittle, 5.0);
    set(DeepMaterial::Silt, 1.5, 0.02, kSoft);
    set(DeepMaterial::Bark, 0.65, 45.0, kWoody);
    set(DeepMaterial::PaleBark, 0.6, 42.0, kWoody);
    set(DeepMaterial::Cactus, 0.9, 3.0, kWoody);
    set(DeepMaterial::Moss, 0.3, 0.02, kSoft);
    set(DeepMaterial::Sandstone, 2.3, 7.0, kBrittle);
    set(DeepMaterial::Clay, 1.8, 1.0, kBrittle, 5.0);
    set(DeepMaterial::SeaIce, 0.92, 0.6, kBrittle, 3.0);
    set(DeepMaterial::Limestone, 2.6, 6.0, kBrittle);
    set(DeepMaterial::Shale, 2.5, 4.0, kBrittle);
    set(DeepMaterial::Slate, 2.8, 50.0, kBrittle, 150.0);
    set(DeepMaterial::Schist, 2.8, 8.0, kBrittle);
    set(DeepMaterial::Gneiss, 2.7, 12.0, kBrittle);
    set(DeepMaterial::Marble, 2.7, 9.0, kBrittle);
    set(DeepMaterial::Granite, 2.7, 12.0, kBrittle);
    set(DeepMaterial::Gabbro, 3.0, 18.0, kBrittle);
    set(DeepMaterial::Basalt, 2.9, 18.0, kBrittle);
    set(DeepMaterial::Andesite, 2.7, 14.0, kBrittle);
    set(DeepMaterial::Tuff, 1.8, 2.0, kBrittle);
    set(DeepMaterial::Peridotite, 3.3, 18.0, kBrittle);
    set(DeepMaterial::Coal, 1.3, 1.5, kBrittle);
    set(DeepMaterial::RockSalt, 2.2, 3.0, kBrittle);
    set(DeepMaterial::IronOre, 4.5, 15.0, kBrittle);
    set(DeepMaterial::CopperOre, 3.2, 10.0, kBrittle);
    set(DeepMaterial::GoldOre, 2.8, 12.0, kBrittle);
    set(DeepMaterial::Quartz, 2.65, 14.0, kBrittle);
    set(DeepMaterial::TinOre, 3.2, 12.0, kBrittle);
    set(DeepMaterial::LeadOre, 4.5, 5.0, kBrittle);
    set(DeepMaterial::ZincOre, 3.5, 6.0, kBrittle);
    set(DeepMaterial::SilverOre, 3.0, 10.0, kBrittle);
    set(DeepMaterial::Bauxite, 2.4, 3.0, kBrittle);
    set(DeepMaterial::NickelOre, 3.3, 15.0, kBrittle);
    set(DeepMaterial::Chromite, 4.3, 12.0, kBrittle);
    set(DeepMaterial::PlatinumOre, 3.3, 18.0, kBrittle);
    set(DeepMaterial::TitaniumOre, 4.0, 15.0, kBrittle);
    set(DeepMaterial::ManganeseOre, 3.7, 10.0, kBrittle);
    set(DeepMaterial::TungstenOre, 3.3, 12.0, kBrittle);
    set(DeepMaterial::UraniumOre, 2.9, 10.0, kBrittle);
    set(DeepMaterial::LithiumOre, 2.9, 12.0, kBrittle);
    set(DeepMaterial::CobaltOre, 3.3, 15.0, kBrittle);
    set(DeepMaterial::RareEarthOre, 3.2, 8.0, kBrittle);
    set(DeepMaterial::Sulfur, 2.0, 1.5, kBrittle);
    set(DeepMaterial::Phosphate, 2.6, 5.0, kBrittle);
    set(DeepMaterial::Graphite, 2.2, 4.0, kBrittle);
    set(DeepMaterial::Gypsum, 2.3, 4.0, kBrittle);
    return out;
}

}  // namespace sphorex::terrain
