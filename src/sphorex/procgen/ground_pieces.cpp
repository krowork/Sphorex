// The library's kinds of pieces: their table, and what is asked of it.
#include "sphorex/procgen/ground_pieces.hpp"

#include "piece_kinds.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>

namespace sphorex::procgen {

using surface::Biome;

namespace {

using K = PieceKind;
using M = terrain::DeepMaterial;

/// In the order of PieceKind.
constexpr std::array<KindData, kPieceKinds> kKinds{{
    {.kind = K::GiantTree, .name = "giant tree", .design = designs::giant_tree},
    {.kind = K::JungleTree, .name = "jungle tree", .design = designs::jungle_tree},
    {.kind = K::Palm, .name = "palm", .design = designs::palm},
    {.kind = K::Oak, .name = "oak", .design = designs::oak,
     .bare = BareTree{{7, 0.4, 1.1, 4.2, 1.15}, 3.5},
     .ages = Ages{M::Bark, M::Leaves, 12.0, 5.9, false, OldShape{8.0, 1.9, 4.6, 2.9, 2.2, 0.0, 3.6, 6}}},
    {.kind = K::Birch, .name = "birch", .design = designs::birch,
     .bare = BareTree{{4, 0.4, 0.8, 2.6, 1.15}, -2.5, true},
     .ages = Ages{M::PaleBark, M::BirchLeaves, 13.0, 3.1, false, OldShape{13.0, 0.0, 2.3, 1.9, 2.0, -5.0, 0.6, 5}}},
    {.kind = K::Spruce, .name = "spruce", .design = designs::spruce,
     .ages = Ages{M::Bark, M::Needles, 17.0, 4.8, true, {}}},
    {.kind = K::SnowySpruce, .name = "snowy spruce", .design = designs::spruce,
     .ages = Ages{M::Bark, M::Needles, 17.0, 4.8, true, {}}},
    {.kind = K::Acacia, .name = "acacia", .design = designs::acacia},
    {.kind = K::Baobab, .name = "baobab", .design = designs::baobab},
    {.kind = K::Bush, .name = "bush", .design = designs::bush},
    {.kind = K::DryBush, .name = "dry bush", .design = designs::dry_bush},
    {.kind = K::DwarfShrub, .name = "dwarf shrub", .design = designs::dwarf_shrub},
    {.kind = K::Log, .name = "log", .design = designs::fallen_log},
    {.kind = K::Saguaro, .name = "saguaro", .design = designs::saguaro},
    {.kind = K::BarrelCactus, .name = "barrel cactus", .design = designs::barrel_cactus},
    {.kind = K::TermiteMound, .name = "termite mound", .design = designs::termite_mound},
    {.kind = K::Boulder, .name = "boulder", .design = designs::boulder},
    {.kind = K::MossyBoulder, .name = "mossy boulder", .design = designs::boulder},
    {.kind = K::SnowyBoulder, .name = "snowy boulder", .design = designs::boulder},
    {.kind = K::StandingStones, .name = "standing stones", .design = designs::standing_stones},
    {.kind = K::SandstoneArch, .name = "sandstone arch", .design = designs::sandstone_arch},
    {.kind = K::SandstoneSpire, .name = "sandstone spire", .design = designs::sandstone_spire},
    {.kind = K::IceBlocks, .name = "ice blocks", .design = designs::ice_blocks},
    {.kind = K::Banyan, .name = "banyan", .design = designs::banyan},
    {.kind = K::FloweringTree, .name = "flowering tree", .design = designs::flowering_tree},
    {.kind = K::Cecropia, .name = "cecropia", .design = designs::cecropia},
    {.kind = K::TreeFern, .name = "tree fern", .design = designs::tree_fern},
    {.kind = K::Beech, .name = "beech", .design = designs::beech,
     .bare = BareTree{{8, 0.55, 1.3, 3.2, 1.5}, 5.0},
     .ages = Ages{M::PaleBark, M::BeechLeaves, 16.0, 5.2, false, OldShape{12.0, 1.7, 3.8, 2.7, 2.5, -2.5, 3.6, 6}}},
    {.kind = K::Poplar, .name = "poplar", .design = designs::poplar,
     .bare = BareTree{{7, 0.2, 0.75, 1.3, 3.0}, -3.0, true}},
    {.kind = K::Pine, .name = "pine", .design = designs::pine,
     .ages = Ages{M::Bark, M::PineNeedles, 17.0, 4.5, true, OldShape{16.0, 1.4, 3.6, 2.6, 1.3, -2.2, 0.6, 6}}},
    {.kind = K::Larch, .name = "larch", .design = designs::larch,
     .bare = BareTree{{8, 0.25, 0.85, 2.0, 1.1}, -3.5, true}},
    {.kind = K::Olive, .name = "olive", .design = designs::olive},
    {.kind = K::Willow, .name = "willow", .design = designs::willow,
     .bare = BareTree{{7, 0.4, 1.0, 4.0, 1.1}, 2.0}},
    {.kind = K::Mangrove, .name = "mangrove", .design = designs::mangrove},
    {.kind = K::MountainPine, .name = "mountain pine", .design = designs::mountain_pine},
    {.kind = K::Hedge, .name = "hedge", .design = designs::hedge},
    {.kind = K::Cypress, .name = "cypress", .design = designs::cypress},
    {.kind = K::StonePine, .name = "stone pine", .design = designs::stone_pine},
    {.kind = K::Sequoia, .name = "sequoia", .design = designs::sequoia},
    {.kind = K::DragonTree, .name = "dragon tree", .design = designs::dragon_tree},
}};
static_assert([] {
    for (std::size_t i = 0; i < kKinds.size(); ++i) {
        if (kKinds[i].kind != static_cast<PieceKind>(i) || kKinds[i].design == nullptr) return false;
    }
    return true;
}(), "a kind is missing or out of its place");

}  // namespace

const KindData* kind_data(PieceKind kind) noexcept {
    const auto i = static_cast<std::size_t>(kind);
    return i < kKinds.size() ? &kKinds[i] : nullptr;
}

const char* to_string(PieceKind kind) {
    if (const KindData* data = kind_data(kind)) return data->name;
    return is_own_piece(kind) ? "own" : "unknown";
}

bool sheds_leaves(PieceKind kind) noexcept {
    const KindData* data = kind_data(kind);
    return data != nullptr && data->bare;
}

bool has_ages(PieceKind kind) noexcept {
    const KindData* data = kind_data(kind);
    return data != nullptr && data->ages;
}

modelling::Piece piece_design(PieceKind kind, Random& random, std::optional<double> heading) {
    const KindData* data = kind_data(kind);
    if (data == nullptr) throw std::invalid_argument("piece_design: not one of the library's kinds");
    const double size = random.uniform(0.85, 1.15);
    const double turn = random.uniform(0.0, modelling::kTurn);
    return data->design(random, {.kind = kind,
                                 .size = size,
                                 .turn = turn,
                                 .tall = 1.0 + 1.7 * (size - 1.0),
                                 .heading = heading});
}

std::span<const PieceKind> pieces_of(Biome biome) {
    using K = PieceKind;
    static constexpr std::array kIce{K::IceBlocks, K::SnowyBoulder};
    static constexpr std::array kTundra{K::DwarfShrub, K::MossyBoulder, K::SnowyBoulder, K::MountainPine};
    static constexpr std::array kColdSteppe{K::DryBush, K::StandingStones, K::Boulder};
    static constexpr std::array kTaiga{K::Spruce, K::SnowySpruce, K::Pine,         K::Larch,
                                       K::Birch,  K::Log,         K::MossyBoulder, K::MountainPine,
                                       K::DwarfShrub};
    static constexpr std::array kColdDesert{K::SandstoneSpire, K::StandingStones, K::DryBush};
    static constexpr std::array kGrassland{K::Oak, K::Poplar, K::Bush, K::Boulder, K::Olive, K::Willow, K::Hedge,
                                           K::Cypress, K::StonePine};
    static constexpr std::array kTemperate{K::Oak,  K::Beech, K::Birch, K::Pine,
                                           K::Poplar, K::Bush, K::Log,   K::MossyBoulder, K::Willow, K::Hedge, K::Sequoia};
    static constexpr std::array kDesert{K::SandstoneArch, K::SandstoneSpire, K::Saguaro, K::BarrelCactus, K::DryBush, K::DragonTree};
    static constexpr std::array kSavanna{K::Acacia, K::Baobab, K::TermiteMound, K::DryBush, K::Mangrove};
    static constexpr std::array kTropical{K::GiantTree, K::JungleTree, K::Banyan,   K::FloweringTree,
                                          K::Cecropia,  K::Palm,       K::TreeFern, K::Bush, K::Mangrove};
    switch (biome) {
        case Biome::Sea: break;
        case Biome::Ice: return kIce;
        case Biome::Tundra: return kTundra;
        case Biome::ColdSteppe: return kColdSteppe;
        case Biome::Taiga: return kTaiga;
        case Biome::ColdDesert: return kColdDesert;
        case Biome::Grassland: return kGrassland;
        case Biome::TemperateForest: return kTemperate;
        case Biome::Desert: return kDesert;
        case Biome::Savanna: return kSavanna;
        case Biome::TropicalForest: return kTropical;
    }
    return {};
}

}  // namespace sphorex::procgen
