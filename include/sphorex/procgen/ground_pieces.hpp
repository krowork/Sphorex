// Sphorex procgen — what stands on the ground of each biome: trees, bushes,
// cacti, stones, arches and blocks of ice, made of the cells of a DeepBall
// and their shapes.
//
// A piece is a few solids (a trunk, a crown, a boulder) given by a function
// of the place around its foot, in metres. Its cells come from the corners
// of the grid that lie within a solid, as the ground's do from its height
// at them:
//
//  * all six corners of a cell within: the whole prism;
//  * the three under it and one or two over it: a top shape, a slope up to
//    those;
//  * the three over it and one or two under it: a bottom shape, an overhang;
//  * otherwise what lies between the corners has no volume, or no shape of
//    a cell has it: nothing.
//
// Cells that share a corner agree on it, so the slopes of neighbours meet:
// a ring of four or eight triangles round a corner of the grid makes a cone,
// the tip of a conifer, where cubes would make a step. The foot of a piece
// is moved to such a corner, where four triangles meet at their right
// angles: a stem is those four columns, some 1.1 m wide with cells of 0.9 m.
//
// A stem that bends goes from such a corner to the next, in slopes, as wide.
//
// The seed turns a piece about its foot and draws its size, its lumps and the
// bends of its trunk: each is another tree, and the same seed gives the same one.
#pragma once

#include "sphorex/cell_shape.hpp"
#include "sphorex/deep_ball.hpp"
#include "sphorex/procgen/piece_modelling.hpp"
#include "sphorex/surface/biomes.hpp"
#include "sphorex/terrain/deep_terrain.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace sphorex::procgen {

enum class PieceKind : std::uint8_t {
    GiantTree,      ///< of the tropical forest: buttresses, and a wide crown in layers over the others
    JungleTree,
    Palm,
    Oak,            ///< a broad, lumpy crown
    Birch,          ///< a slender one on a pale stem
    Spruce,         ///< cones over each other
    SnowySpruce,
    Acacia,         ///< a flat crown over a trunk that forks low
    Baobab,
    Bush,
    DryBush,
    DwarfShrub,     ///< of the tundra, wider than high
    Log,            ///< fallen, with moss
    Saguaro,        ///< a cactus with arms
    BarrelCactus,
    TermiteMound,
    Boulder,
    MossyBoulder,
    SnowyBoulder,
    StandingStones,
    SandstoneArch,
    SandstoneSpire, ///< a hard cap on a neck worn thin
    IceBlocks,      ///< leaning blades of a broken sheet
    Banyan,         ///< a low, very broad crown over many trunks
    FloweringTree,  ///< of the tropical forest, all in blossom
    Cecropia,       ///< an umbrella of silvery leaves on a thin pale stem
    TreeFern,       ///< fronds on a low stem, under the trees
    Beech,          ///< a tall, dense egg of a crown
    Poplar,         ///< a column
    Pine,           ///< a flat crown high on a bare stem
    Larch,          ///< a slender, light conifer
    Olive,          ///< silvery tufts over a short, thick, twisted trunk
    Willow,         ///< a dome that hangs down nearly to the ground
    Mangrove,       ///< on arching roots, by the sea
    MountainPine,   ///< dwarfed and bent by the wind, at the tree line
    Hedge,          ///< a wild one: bushes grown together in a crooked row
    Cypress,        ///< a dark, pointed column in leaf from the ground
    StonePine,      ///< a parasol over a tall bare trunk
    Sequoia,        ///< the tallest: a narrow crown high on a huge trunk
    DragonTree,     ///< of the desert: boughs that fan out under a dense, flat dome
};
inline constexpr std::size_t kPieceKinds = 40;
/// The kinds from this number on are never the library's: PieceCatalogue::add()
/// gives them out.
inline constexpr std::uint8_t kFirstOwnPiece = 128;
static_assert(kPieceKinds <= kFirstOwnPiece);
[[nodiscard]] constexpr bool is_own_piece(PieceKind kind) noexcept {
    return static_cast<std::uint8_t>(kind) >= kFirstOwnPiece;
}

/// How far on a tree is: what sets one age from another is its outline, as the
/// cells are too thick for twigs.
enum class TreeAge : std::uint8_t {
    Sapling,  ///< some 2 to 4 m high, in leaf from near the ground
    Young,    ///< narrow and pointed, on a thin straight stem
    Mature,   ///< piece_design()
    Old,      ///< a thick trunk, a broad crown in tufts with gaps, dead boughs
    Dead,     ///< standing, without leaves, its top broken
    Stump,    ///< with moss
};
inline constexpr std::size_t kTreeAges = 6;
[[nodiscard]] const char* to_string(TreeAge age);

/// "own" for those of a PieceCatalogue.
[[nodiscard]] const char* to_string(PieceKind kind);

/// What of the library's stands on the ground of a biome (nothing on the sea).
[[nodiscard]] std::span<const PieceKind> pieces_of(surface::Biome biome);

/// A cell of the ball, what a piece puts in it and its shape.
struct PieceCell {
    DeepCellId id;
    terrain::DeepMaterial material = terrain::DeepMaterial::Air;
    CellShape shape = CellShape::Normal;

    friend bool operator==(const PieceCell&, const PieceCell&) = default;
};

/// The cells of a piece whose foot stands at a point (from the ball's
/// centre, on the ground), each once, column by column (by base and path) and
/// upwards, all hanging together from the ground by their corners. What
/// is rooted goes on down kRootsM under the foot (or two cells), so that on a
/// slope no side of it hangs over the ground: put them only where there is
/// air. They are cells of a level of detail (the ids, of their first
/// cells): the same piece, coarser, without what is too thin for it; maybe
/// none at all. A hedge runs along `heading` (rad from the east, towards the
/// north), if given, and not where its seed turns it.
/// Throws std::invalid_argument unless the point is within the ball, over
/// its centre, and the ball has the level.
[[nodiscard]] std::vector<PieceCell> piece_cells(const DeepBall& ball, PieceKind kind, const Vec3& foot,
                                                 std::uint64_t seed, int level = 0, std::optional<double> heading = {});
/// The same of any piece: one of piece_design(), or modelled anew. Throws for a
/// reach or a height not over 0 too.
[[nodiscard]] std::vector<PieceCell> piece_cells(const DeepBall& ball, const modelling::Piece& piece, const Vec3& foot,
                                                 std::uint64_t seed, int level = 0);
inline constexpr double kRootsM = 4.0;

/// What one of the library's kinds is made of, its size and its bends drawn
/// from `random`. Throws std::invalid_argument for a kind that is not.
[[nodiscard]] modelling::Piece piece_design(PieceKind kind, Random& random, std::optional<double> heading = {});

/// Has a kind a design without its leaves: the trees that shed them (oaks,
/// beeches, birches, poplars, willows and larches)?
[[nodiscard]] bool sheds_leaves(PieceKind kind) noexcept;
/// One of those without its leaves: the trunk of piece_design() for the same
/// draws, and the boughs its crown hides. Throws std::invalid_argument for a
/// kind that does not shed them.
[[nodiscard]] modelling::Piece bare_design(PieceKind kind, Random& random);

/// Has a kind a design for each age: oaks, beeches, birches, spruces and pines?
[[nodiscard]] bool has_ages(PieceKind kind) noexcept;
/// One of those at an age: piece_design() for a mature one. `bare`: without
/// its leaves, for those that shed them (the dead and the stumps have none
/// either way). Throws std::invalid_argument for a kind without ages, or to be
/// bare without shedding them.
[[nodiscard]] modelling::Piece aged_design(PieceKind kind, TreeAge age, Random& random, bool bare = false);

}  // namespace sphorex::procgen
