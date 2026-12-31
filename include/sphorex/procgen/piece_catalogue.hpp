// Sphorex procgen — which pieces there are and where each grows: those of the
// library (ground_pieces.hpp) in their biomes, to begin with, and those added.
// A GroundCover stands them on a planet.
#pragma once

#include "sphorex/procgen/ground_pieces.hpp"
#include "sphorex/procgen/piece_modelling.hpp"
#include "sphorex/random.hpp"
#include "sphorex/surface/biomes.hpp"
#include "sphorex/terrain/deep_material.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace sphorex::procgen {

/// A tree's crown seen from over it (m²; 0 for what is not a tree), its height
/// (m) and its colour: what is left of the tree from afar.
struct PieceCrown {
    double area_m2 = 0.0;
    double height_m = 0.0;
    terrain::DeepMaterial material = terrain::DeepMaterial::Leaves;
};

struct GroundPiece {
    /// What it is, for DeepEdits: another when its design changes.
    std::string name;
    /// Models one, all that is not alike in two of them drawn from `random`. A
    /// GroundCover has eight made of each piece, and turns them. `heading` is the way
    /// one of a row goes (GrowthHabit::Row; rad from the east, towards the north). Called from several threads.
    std::function<modelling::Piece(Random& random, std::optional<double> heading)> design;
    /// Bounds of any it models, whose reach and height are cut to them (m).
    double reach_m = 14.0;
    double height_m = 40.0;
    /// It grows by how wet the climate is, and keeps off where others have the
    /// ground; stones do not.
    bool plant = true;
    /// The steepest ground it stands on (m up per m across). Plants are fewer
    /// and fewer from about half as steep.
    double steepest = 0.6;
    /// Around a great one, how far the small ones keep off (m).
    double clear_m = 8.0;
    PieceCrown crown = {};
    /// The same without its leaves, for a tree that sheds them (GroundCover's
    /// TreeLeaves), within the same bounds; none for the others.
    std::function<modelling::Piece(Random& random)> bare = {};
    /// One of an age, for a tree that is not alike at all of them, within the
    /// same bounds; `without_leaves`: only asked for if it has a bare design. Then
    /// the crown above is of a mature one, and a GroundCover has one made of each age. None: all are as `design` says.
    std::function<modelling::Piece(Random& random, TreeAge age, bool without_leaves)> aged = {};
};

/// How a kind spreads: anywhere, in woods with clearings, in groves, in the
/// thickets of a forest (in its clearings and at its edges) or of open land
/// (more around its groves), or in rows.
enum class GrowthHabit : std::uint8_t { Anywhere, Wood, Grove, Clearing, Scrub, Row };

/// Where in its biome a kind grows: all over, or only by the water, low by the
/// sea, where it is warm, or on mountains near the tree line.
enum class GrowthSite : std::uint8_t { All, Bank, Shore, Warm, TreeLine };

struct Growth {
    PieceKind kind{};
    double chance = 0.0;  ///< at a place, in [0, 1]
    GrowthHabit habit = GrowthHabit::Anywhere;
    GrowthSite site = GrowthSite::All;
    /// All of them of this age; none: of every one, as GroundCover has them.
    /// Only for a piece with ages (GroundPiece::aged).
    std::optional<TreeAge> age = {};
};

class PieceCatalogue {
public:
    static constexpr double kMostReachM = 30.0;
    static constexpr double kMostHeightM = 100.0;
    static constexpr double kMostClearM = 11.0;
    /// The most growths a biome has, small or great.
    static constexpr std::size_t kMostGrowths = 24;

    /// The library's.
    PieceCatalogue();

    /// Adds a piece, which grows nowhere yet (grow()), and gives its kind.
    /// Throws std::invalid_argument without a design, out of the limits above
    /// or for more than 128 of them.
    PieceKind add(GroundPiece piece);
    /// Any of them, the library's too. Throws std::invalid_argument for none.
    [[nodiscard]] const GroundPiece& piece(PieceKind kind) const;

    /// Has a kind grow in a biome besides what does: at the small places, of
    /// GroundCover::kSmallPlaceM2, or at the great ones, 16 times as large. A place has
    /// one piece at most: where the chances of all add up to more than 1, the
    /// last ones give way. Throws std::invalid_argument for the sea, a kind that
    /// is not here, an age for one without them, a chance out of [0, 1] or more
    /// than kMostGrowths.
    void grow(surface::Biome biome, const Growth& growth, bool great = false);
    /// Has a kind, or all of them, grow there no more.
    void remove(surface::Biome biome, PieceKind kind);
    void clear(surface::Biome biome);

    [[nodiscard]] std::span<const Growth> growths(surface::Biome biome, bool great) const noexcept {
        return growths_[static_cast<std::size_t>(biome)][great ? 1 : 0];
    }
    /// What was changed of the library's, in a line, for GroundCover::name();
    /// empty if nothing.
    [[nodiscard]] const std::string& changes() const noexcept { return changes_; }

private:
    [[nodiscard]] std::size_t index_of(PieceKind kind) const;

    std::vector<GroundPiece> pieces_;  ///< the library's by kind, then the others
    std::array<std::array<std::vector<Growth>, 2>, surface::kBiomeCount> growths_;  ///< small and great
    std::string changes_;
};

}  // namespace sphorex::procgen
