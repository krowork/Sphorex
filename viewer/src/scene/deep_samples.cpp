#include "scene/deep_samples.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sphorex::viewer {

namespace {

using procgen::PieceKind;
using terrain::DeepMaterial;

std::string word_of(surface::Biome biome) {
    std::string word = surface::to_string(biome);
    std::ranges::replace(word, ' ', '-');
    return word;
}

/// Where a piece stands: how far ahead of the eye, how much room it takes to
/// each side of its middle, and how much it leaves free in the middle of the
/// view for those behind it (m).
struct Room {
    double ahead = 0.0;
    double half = 0.0;
    double gap = 0.0;
};
Room room_of(PieceKind kind) {
    switch (kind) {
        case PieceKind::GiantTree: return {62.0, 14.0, 8.0};
        case PieceKind::JungleTree: return {34.0, 7.0, 0.0};
        case PieceKind::Palm: return {22.0, 6.0, 8.0};
        case PieceKind::Banyan: return {34.0, 10.0, 0.0};
        case PieceKind::FloweringTree: return {34.0, 6.5, 6.0};
        case PieceKind::Cecropia: return {28.0, 6.0, 0.0};
        case PieceKind::TreeFern: return {16.0, 4.5, 4.0};
        case PieceKind::Beech: return {34.0, 7.0, 4.0};
        case PieceKind::Poplar: return {45.0, 3.5, 0.0};
        case PieceKind::Pine: return {32.0, 6.0, 4.0};
        case PieceKind::Larch: return {30.0, 4.5, 8.0};
        case PieceKind::Olive: return {21.0, 5.0, 8.0};
        case PieceKind::Willow: return {42.0, 7.0, 6.0};
        case PieceKind::Mangrove: return {38.0, 4.5, 0.0};
        case PieceKind::MountainPine: return {15.0, 4.0, 2.0};
        case PieceKind::Oak: return {30.0, 9.0, 5.0};
        case PieceKind::Acacia: return {30.0, 8.5, 0.0};
        case PieceKind::Baobab: return {30.0, 8.5, 0.0};
        case PieceKind::Birch: return {25.0, 5.0, 8.0};
        case PieceKind::Spruce: return {27.0, 6.0, 0.0};
        case PieceKind::SnowySpruce: return {27.0, 6.0, 0.0};
        case PieceKind::SandstoneArch: return {45.0, 10.0, 0.0};
        case PieceKind::SandstoneSpire: return {45.0, 6.0, 20.0};
        case PieceKind::IceBlocks: return {19.0, 7.0, 0.0};
        case PieceKind::StandingStones: return {20.0, 6.5, 0.0};
        case PieceKind::Saguaro: return {20.0, 4.0, 4.0};
        case PieceKind::Boulder: return {16.0, 5.0, 3.0};
        case PieceKind::MossyBoulder: return {16.0, 5.0, 5.0};
        case PieceKind::SnowyBoulder: return {24.0, 6.0, 12.0};
        case PieceKind::Log: return {11.0, 4.5, 0.0};
        case PieceKind::TermiteMound: return {14.0, 3.0, 0.0};
        case PieceKind::Bush: return {11.0, 2.5, 4.0};
        case PieceKind::DryBush: return {10.0, 2.5, 4.0};
        case PieceKind::DwarfShrub: return {10.0, 3.0, 0.0};
        case PieceKind::BarrelCactus: return {10.0, 2.0, 1.0};
        case PieceKind::Hedge: return {13.0, 6.0, 4.0};
        case PieceKind::Cypress: return {45.0, 3.5, 0.0};
        case PieceKind::StonePine: return {38.0, 7.5, 6.0};
        case PieceKind::Sequoia: return {62.0, 8.0, 8.0};
        case PieceKind::DragonTree: return {30.0, 6.5, 5.0};
    }
    return {};
}

}  // namespace

std::optional<surface::Biome> biome_named(std::string_view word) {
    for (std::size_t i = 0; i < surface::kBiomeCount; ++i) {
        const auto biome = static_cast<surface::Biome>(i);
        if (biome != surface::Biome::Sea && word == word_of(biome)) return biome;
    }
    return std::nullopt;
}

std::string biome_words() {
    std::string words;
    for (std::size_t i = 0; i < surface::kBiomeCount; ++i) {
        const auto biome = static_cast<surface::Biome>(i);
        if (biome == surface::Biome::Sea) continue;
        if (!words.empty()) words += ", ";
        words += word_of(biome);
    }
    return words;
}

std::size_t set_samples(DeepWorld& world, const DeepCamera& camera, surface::Biome biome) {
    // Each kind twice, those as far as each other in a row, shared between
    // its two sides, so that the eye sees between them.
    struct Row {
        double ahead = 0.0;
        double left = 0.0, right = 0.0;  ///< taken so far
    };
    std::vector<Row> rows;
    DeepCamera level = camera;
    level.pitch = 0.0;
    const DeepCamera::Frame f = level.frame();
    const terrain::DeepTerrain& terrain = world.terrain();
    std::size_t set = 0;
    std::uint64_t seed = 1;
    for (const int copy : {0, 1}) {
        for (const PieceKind kind : procgen::pieces_of(biome)) {
            const Room room = room_of(kind);
            auto row = std::ranges::find(rows, room.ahead, &Row::ahead);
            if (row == rows.end()) row = rows.insert(rows.end(), Row{room.ahead, 0.0, 0.0});
            const bool to_left = row->left < row->right || (row->left == row->right && copy == 0);
            double& taken = to_left ? row->left : row->right;
            const double aside = (to_left ? -1.0 : 1.0) * (std::max(taken, room.gap) + room.half);
            taken = std::max(taken, room.gap) + 2.0 * room.half;
            const Vec3 dir = (camera.eye + f.ahead * room.ahead + f.right * aside).normalized();
            const Vec3 foot = dir * (terrain.sea_radius() + terrain.elevation(dir, 0));
            // With gaps in their crowns where the trees of the planet have them.
            Random random(derive_seed(seed, static_cast<std::uint64_t>(kind)));
            const bool gaps = world.ball().shell_thickness() <= procgen::kGapsCellM;
            for (const procgen::PieceCell& piece :
                 procgen::piece_cells(world.ball(), procgen::piece_design(kind, random), foot, seed, 0, gaps)) {
                const auto air = static_cast<std::uint8_t>(DeepMaterial::Air);
                if (world.edits().contents(world.ball().cell_of(piece.id)) != air) continue;
                world.store().set(piece.id, static_cast<std::uint8_t>(piece.material));
                ++set;
            }
            ++seed;
        }
    }
    return set;
}

}  // namespace sphorex::viewer
