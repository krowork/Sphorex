#include "sphorex/procgen/piece_catalogue.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace sphorex::procgen {

using surface::Biome;
using terrain::DeepMaterial;

namespace {

/// The tallest of the library's pieces, and the farthest any of them reaches (m).
constexpr double kStandardReachM = 14.0;
constexpr double kStandardHeightM = 40.0;

struct BiomeGrowth {
    std::span<const Growth> small, great;
};

BiomeGrowth growth_of(Biome biome) {
    using K = PieceKind;
    using enum GrowthHabit;
    constexpr GrowthSite All = GrowthSite::All;
    constexpr TreeAge Sapling = TreeAge::Sapling;
    // Those of a site go after the others, which keep their places, and the
    // thickets and the hedges last: where all does not fit, they give way.
    // The saplings come up in the clearings, among the bushes.
    static constexpr std::array kIce{Growth{K::SnowyBoulder, 0.004}};
    static constexpr std::array kIceGreat{Growth{K::IceBlocks, 0.03}};
    static constexpr std::array kTundra{Growth{K::DwarfShrub, 0.13}, Growth{K::MossyBoulder, 0.006},
                                        Growth{K::SnowyBoulder, 0.004},
                                        Growth{K::MountainPine, 0.12, Anywhere, GrowthSite::TreeLine},
                                        Growth{K::DwarfShrub, 0.35, Scrub}};
    static constexpr std::array kSteppe{Growth{K::DryBush, 0.08}, Growth{K::Boulder, 0.005}, Growth{K::DryBush, 0.35, Scrub}};
    static constexpr std::array kSteppeGreat{Growth{K::StandingStones, 0.02}};
    static constexpr std::array kTaiga{Growth{K::Spruce, 0.28, Wood}, Growth{K::Pine, 0.092, Wood},
                                       Growth{K::Larch, 0.06, Wood},  Growth{K::Birch, 0.046, Wood},
                                       Growth{K::Log, 0.012, Wood},   Growth{K::MossyBoulder, 0.010},
                                       Growth{K::MountainPine, 0.18, Anywhere, GrowthSite::TreeLine},
                                       Growth{K::DwarfShrub, 0.05}, Growth{K::DwarfShrub, 0.40, Clearing},
                                       Growth{K::Spruce, 0.12, Clearing, All, Sapling}, Growth{K::Pine, 0.05, Clearing, All, Sapling},
                                       Growth{K::Birch, 0.05, Clearing, All, Sapling}};
    static constexpr std::array kColdDesert{Growth{K::DryBush, 0.02}, Growth{K::DryBush, 0.12, Scrub}};
    static constexpr std::array kColdDesertGreat{Growth{K::SandstoneSpire, 0.025}, Growth{K::StandingStones, 0.03}};
    static constexpr std::array kGrassland{Growth{K::Oak, 0.09, Grove}, Growth{K::Poplar, 0.02, Grove}, Growth{K::Bush, 0.045},
                                           Growth{K::Boulder, 0.004}, Growth{K::Olive, 0.09, Grove, GrowthSite::Warm},
                                           Growth{K::Cypress, 0.035, Grove, GrowthSite::Warm},
                                           Growth{K::StonePine, 0.045, Grove, GrowthSite::Warm},
                                           Growth{K::Willow, 0.10, Anywhere, GrowthSite::Bank}, Growth{K::Hedge, 0.60, Row},
                                           Growth{K::Bush, 0.45, Scrub}, Growth{K::Oak, 0.05, Scrub, All, Sapling}};
    static constexpr std::array kTemperate{Growth{K::Oak, 0.17, Wood},   Growth{K::Beech, 0.105, Wood},
                                           Growth{K::Birch, 0.08, Wood}, Growth{K::Pine, 0.052, Wood},
                                           Growth{K::Poplar, 0.025, Wood}, Growth{K::Bush, 0.09},
                                           Growth{K::Log, 0.012, Wood},  Growth{K::MossyBoulder, 0.010},
                                           Growth{K::Willow, 0.15, Anywhere, GrowthSite::Bank}, Growth{K::Hedge, 0.70, Row},
                                           Growth{K::Bush, 0.50, Clearing},
                                           Growth{K::Oak, 0.08, Clearing, All, Sapling}, Growth{K::Beech, 0.05, Clearing, All, Sapling},
                                           Growth{K::Birch, 0.06, Clearing, All, Sapling}, Growth{K::Pine, 0.03, Clearing, All, Sapling}};
    // In the hearts of the woods alone.
    static constexpr std::array kTemperateGreat{Growth{K::Sequoia, 0.25, Grove}};
    static constexpr std::array kDesert{Growth{K::Saguaro, 0.014}, Growth{K::BarrelCactus, 0.014}, Growth{K::DryBush, 0.012}, Growth{K::DragonTree, 0.006},
                                        Growth{K::DryBush, 0.10, Scrub}};
    static constexpr std::array kDesertGreat{Growth{K::SandstoneArch, 0.012}, Growth{K::SandstoneSpire, 0.022}};
    static constexpr std::array kSavanna{Growth{K::Acacia, 0.02}, Growth{K::Acacia, 0.06, Grove},
                                         Growth{K::TermiteMound, 0.006}, Growth{K::DryBush, 0.06},
                                         Growth{K::Mangrove, 0.20, Anywhere, GrowthSite::Shore}, Growth{K::DryBush, 0.35, Scrub}};
    static constexpr std::array kSavannaGreat{Growth{K::Baobab, 0.05}};
    static constexpr std::array kTropical{Growth{K::JungleTree, 0.215, Wood}, Growth{K::Banyan, 0.035, Wood},
                                          Growth{K::FloweringTree, 0.010, Wood}, Growth{K::Cecropia, 0.05, Wood},
                                          Growth{K::Palm, 0.06}, Growth{K::TreeFern, 0.05}, Growth{K::Bush, 0.13},
                                          Growth{K::Mangrove, 0.30, Anywhere, GrowthSite::Shore}, Growth{K::Bush, 0.45, Clearing}};
    static constexpr std::array kTropicalGreat{Growth{K::GiantTree, 0.35, Wood}};
    switch (biome) {
        case Biome::Sea: break;
        case Biome::Ice: return {kIce, kIceGreat};
        case Biome::Tundra: return {kTundra, {}};
        case Biome::ColdSteppe: return {kSteppe, kSteppeGreat};
        case Biome::Taiga: return {kTaiga, {}};
        case Biome::ColdDesert: return {kColdDesert, kColdDesertGreat};
        case Biome::Grassland: return {kGrassland, {}};
        case Biome::TemperateForest: return {kTemperate, kTemperateGreat};
        case Biome::Desert: return {kDesert, kDesertGreat};
        case Biome::Savanna: return {kSavanna, kSavannaGreat};
        case Biome::TropicalForest: return {kTropical, kTropicalGreat};
    }
    return {};
}

/// Is it a plant, which grows by how wet it is?
bool is_plant(PieceKind kind) {
    using K = PieceKind;
    switch (kind) {
        case K::Boulder:
        case K::MossyBoulder:
        case K::SnowyBoulder:
        case K::StandingStones:
        case K::SandstoneArch:
        case K::SandstoneSpire:
        case K::IceBlocks:
        case K::TermiteMound: return false;
        default: return true;
    }
}

PieceCrown crown_of(PieceKind kind) {
    switch (kind) {
        case PieceKind::GiantTree: return {380.0, 30.0, DeepMaterial::GiantLeaves};
        case PieceKind::JungleTree: return {95.0, 18.0, DeepMaterial::JungleLeaves};
        case PieceKind::Palm: return {45.0, 13.0, DeepMaterial::PalmLeaves};
        case PieceKind::Oak: return {110.0, 12.0, DeepMaterial::Leaves};
        case PieceKind::Birch: return {30.0, 13.0, DeepMaterial::BirchLeaves};
        case PieceKind::Spruce: return {70.0, 17.0, DeepMaterial::Needles};
        case PieceKind::Acacia: return {130.0, 9.0, DeepMaterial::DryLeaves};
        case PieceKind::Baobab: return {120.0, 12.0, DeepMaterial::BaobabLeaves};
        case PieceKind::Banyan: return {190.0, 13.0, DeepMaterial::BanyanLeaves};
        case PieceKind::FloweringTree: return {75.0, 17.0, DeepMaterial::Blossom};
        case PieceKind::Cecropia: return {55.0, 12.0, DeepMaterial::CecropiaLeaves};
        case PieceKind::Beech: return {85.0, 15.0, DeepMaterial::BeechLeaves};
        case PieceKind::Poplar: return {16.0, 17.0, DeepMaterial::PoplarLeaves};
        case PieceKind::Pine: return {50.0, 16.0, DeepMaterial::PineNeedles};
        case PieceKind::Olive: return {40.0, 6.0, DeepMaterial::OliveLeaves};
        case PieceKind::Willow: return {95.0, 10.0, DeepMaterial::WillowLeaves};
        case PieceKind::Mangrove: return {55.0, 8.5, DeepMaterial::MangroveLeaves};
        case PieceKind::Larch: return {30.0, 15.0, DeepMaterial::LarchNeedles};
        case PieceKind::Cypress: return {15.0, 14.0, DeepMaterial::CypressNeedles};
        case PieceKind::StonePine: return {110.0, 13.0, DeepMaterial::StonePineNeedles};
        case PieceKind::Sequoia: return {95.0, 31.0, DeepMaterial::SequoiaNeedles};
        case PieceKind::DragonTree: return {85.0, 8.0, DeepMaterial::DragonTreeLeaves};
        default: return {};
    }
}

/// The steepest ground a kind stands on (m up per m across).
double steepest(PieceKind kind) {
    using K = PieceKind;
    switch (kind) {
        case K::GiantTree:
        case K::Sequoia:
        case K::Baobab: return 0.5;
        case K::SandstoneArch:
        case K::SandstoneSpire:
        case K::StandingStones:
        case K::IceBlocks:
        case K::Log: return 0.35;
        case K::Hedge: return 0.45;  // as long as it is
        case K::Boulder:
        case K::MossyBoulder:
        case K::SnowyBoulder: return 0.9;
        case K::Bush:
        case K::DryBush:
        case K::DwarfShrub:
        case K::MountainPine: return 1.2;
        // Of the mountains, up to some 43 degrees.
        case K::Spruce:
        case K::SnowySpruce:
        case K::Pine:
        case K::Larch:
        case K::Birch: return 0.95;
        // Of plains and banks.
        case K::Acacia:
        case K::Palm:
        case K::Willow:
        case K::Mangrove: return 0.7;
        default: return 0.85;
    }
}

/// Around a great piece, how far the small ones keep off (m).
double clear_of(PieceKind kind) {
    switch (kind) {
        case PieceKind::GiantTree: return 7.0;
        case PieceKind::SandstoneArch: return 11.0;
        default: return 8.0;
    }
}

std::size_t at_biome(Biome biome) {
    const auto b = static_cast<std::size_t>(biome);
    if (b >= surface::kBiomeCount || biome == Biome::Sea) {
        throw std::invalid_argument("PieceCatalogue: nothing grows in that biome");
    }
    return b;
}

bool within(double value, double least, double most) { return value >= least && value <= most; }

}  // namespace

PieceCatalogue::PieceCatalogue() {
    pieces_.reserve(kPieceKinds);
    for (std::size_t k = 0; k < kPieceKinds; ++k) {
        const auto kind = static_cast<PieceKind>(k);
        pieces_.push_back({.name = to_string(kind),
                           .design = [kind](Random& random,
                                            std::optional<double> heading) { return piece_design(kind, random, heading); },
                           .reach_m = kStandardReachM,
                           .height_m = kStandardHeightM,
                           .plant = is_plant(kind),
                           .steepest = steepest(kind),
                           .clear_m = clear_of(kind),
                           .crown = crown_of(kind)});
        if (sheds_leaves(kind)) pieces_.back().bare = [kind](Random& random) { return bare_design(kind, random); };
        if (has_ages(kind)) {
            pieces_.back().aged = [kind](Random& random, TreeAge age, bool bare) { return aged_design(kind, age, random, bare); };
        }
    }
    for (std::size_t b = 0; b < surface::kBiomeCount; ++b) {
        const BiomeGrowth of = growth_of(static_cast<Biome>(b));
        growths_[b][0].assign(of.small.begin(), of.small.end());
        growths_[b][1].assign(of.great.begin(), of.great.end());
    }
}

std::size_t PieceCatalogue::index_of(PieceKind kind) const {
    const auto k = static_cast<std::size_t>(kind);
    return is_own_piece(kind) ? k - kFirstOwnPiece + kPieceKinds : k < kPieceKinds ? k : pieces_.size();
}

const GroundPiece& PieceCatalogue::piece(PieceKind kind) const {
    const std::size_t i = index_of(kind);
    if (i >= pieces_.size()) throw std::invalid_argument("PieceCatalogue: no such piece");
    return pieces_[i];
}

PieceKind PieceCatalogue::add(GroundPiece piece) {
    if (!piece.design) throw std::invalid_argument("PieceCatalogue: a piece without a design");
    if (!within(piece.reach_m, 0.1, kMostReachM) || !within(piece.height_m, 0.1, kMostHeightM)) {
        throw std::invalid_argument("PieceCatalogue: a piece too wide, too high or of no size");
    }
    if (!within(piece.steepest, 0.0, 10.0) || !within(piece.clear_m, 0.0, kMostClearM) ||
        !within(piece.crown.area_m2, 0.0, 1e4) || !within(piece.crown.height_m, 0.0, kMostHeightM)) {
        throw std::invalid_argument("PieceCatalogue: a slope, a clearing or a crown out of range");
    }
    const std::size_t own = pieces_.size() - kPieceKinds;
    if (own >= 256u - kFirstOwnPiece) throw std::invalid_argument("PieceCatalogue: too many pieces");
    char text[200];
    std::snprintf(text, sizeof text, "\" %a %a %d %a %a %a %a %d%s;", piece.reach_m, piece.height_m, piece.plant ? 1 : 0,
                  piece.steepest, piece.clear_m, piece.crown.area_m2, piece.crown.height_m,
                  static_cast<int>(piece.crown.material), piece.aged ? " aged" : "");
    changes_ += " piece \"" + piece.name + text;
    pieces_.push_back(std::move(piece));
    return static_cast<PieceKind>(kFirstOwnPiece + own);
}

void PieceCatalogue::grow(Biome biome, const Growth& growth, bool great) {
    std::vector<Growth>& of = growths_[at_biome(biome)][great ? 1 : 0];
    const GroundPiece& of_kind = piece(growth.kind);  // it must be one
    if (growth.age && !of_kind.aged) {
        throw std::invalid_argument("PieceCatalogue: an age for a piece without ages");
    }
    if (!within(growth.chance, 0.0, 1.0)) throw std::invalid_argument("PieceCatalogue: a chance out of [0, 1]");
    if (of.size() >= kMostGrowths) throw std::invalid_argument("PieceCatalogue: too many growths in a biome");
    char text[120];
    std::snprintf(text, sizeof text, " %s %d of %d %a %d %d %d;", great ? "great" : "small", static_cast<int>(biome),
                  static_cast<int>(growth.kind), growth.chance, static_cast<int>(growth.habit),
                  static_cast<int>(growth.site), growth.age ? static_cast<int>(*growth.age) : -1);
    changes_ += text;
    of.push_back(growth);
}

void PieceCatalogue::remove(Biome biome, PieceKind kind) {
    bool any = false;
    for (std::vector<Growth>& of : growths_[at_biome(biome)]) {
        any = std::erase_if(of, [&](const Growth& g) { return g.kind == kind; }) > 0 || any;
    }
    if (any) {
        changes_ += " no " + std::to_string(static_cast<int>(kind)) + " in " + std::to_string(static_cast<int>(biome)) + ";";
    }
}

void PieceCatalogue::clear(Biome biome) {
    for (std::vector<Growth>& of : growths_[at_biome(biome)]) of.clear();
    changes_ += " none in " + std::to_string(static_cast<int>(biome)) + ";";
}

}  // namespace sphorex::procgen
