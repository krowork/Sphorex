// What stands on the ground of a DeepTerrain (DeepCover), laid over its
// columns as cells: its pieces, grown once for each level and kept, or in the
// coarser levels the crowns of its canopy (not part of the public headers).
#pragma once

#include "ground_column.hpp"
#include "one_maker.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sphorex::terrain {

/// A piece of the cover in a level's cells, by columns, as a tree has
/// thousands of cells in each hundred of columns; never one without cells.
struct CoverPiece {
    struct Cell {
        std::uint32_t shell;  ///< CoverCell::shell
        DeepMaterial material;
    };
    /// Cells over each other of one material: a crown is mostly of leaves in
    /// others, which take no room so.
    struct Run {
        std::uint32_t shell;  ///< of the lowest
        std::uint16_t count;
        DeepMaterial material;
    };
    struct Column {
        std::uint64_t path;   ///< CoverCell::path
        std::uint32_t first;  ///< of its runs: they go on to the next column's
        std::uint8_t base;
    };

    CoverPiece(std::span<const CoverCell> sorted, int level, const Vec3& foot);
    /// Calls `visit` with each of its cells in a column, from the lowest up,
    /// until it gives false.
    template <class Visit>
    void each_cell(const Column& column, Visit&& visit) const {
        for (std::uint32_t i = column.first; i < (&column)[1].first; ++i) {
            for (std::uint32_t n = 0; n < runs[i].count; ++n) {
                if (!visit(Cell{runs[i].shell + (n << level), runs[i].material})) return;
            }
        }
    }

    std::vector<Column> columns;  ///< by base and path, and one more after the last
    std::vector<Run> runs;        ///< of each column, by shell
    int level;                    ///< of its cells
    Vec3 foot;
    double reach2 = 0.0;    ///< its columns' middles are within this of the foot, on the unit sphere, squared
    double highest = 0.0;  ///< its top's radius
};

/// Its functions may be called from several threads.
class CoverLayer {
public:
    /// The ball, the cover and the water line must outlive it.
    CoverLayer(const DeepBall& ball, const DeepCover& cover, const WaterLine& water);

    /// The coarsest level with anything of the cover.
    [[nodiscard]] int coarsest_level() const noexcept { return canopy_level_; }
    [[nodiscard]] int coarsest_piece_level() const noexcept { return piece_level_; }
    [[nodiscard]] std::uint64_t version() const { return cover_.version(); }
    /// How far it may stand over a ground at most `highest_m` over the sea (m).
    [[nodiscard]] double max_over_m(double highest_m) const { return cover_.max_over_m(highest_m); }

    using Pieces = std::vector<std::shared_ptr<const CoverPiece>>;
    /// Adds to a tile, whose ground is known, what stands near it.
    void stand_on(ColumnTile& tile, const ChunkGeometry& geometry, CoverProbe& probe) const;
    /// The pieces of a tile's places.
    [[nodiscard]] Pieces pieces_of(const ColumnTile& tile, int level, CoverProbe& probe) const;
    /// Lays the pieces, or the crowns, over the columns of a chunk, and those
    /// of its halo over and under it.
    void lay_over_chunk(const ChunkGeometry& geometry, const ColumnTile& tile, const Pieces& pieces, ChunkCells& out,
                        ChunkHalo* halo) const;
    /// And over a column across a chunk's edge.
    void lay_across(const ChunkGeometry& geometry, const ChunkCell& across, const SphericalQuad& quad,
                    GroundColumn& ground, const Pieces& pieces, std::uint8_t* out) const;
    /// What it puts in one cell of the ball of a level it has, `thick` thick
    /// about its middle, in the column `column`: air for nothing.
    [[nodiscard]] DeepMaterial in_cell(const ChunkCell& cell, double middle, double thick, const SphericalQuad& column,
                                       const GroundColumn& ground, CoverProbe& probe) const;

private:
    struct PieceKey {
        std::uint64_t path;
        std::uint64_t version;  ///< DeepCover::version()
        std::uint8_t base, depth, level;
        friend bool operator==(const PieceKey&, const PieceKey&) = default;
    };
    struct PieceHash {
        std::size_t operator()(const PieceKey& k) const noexcept;
    };
    /// The piece at a place, grown or as kept; null for none.
    [[nodiscard]] std::shared_ptr<const CoverPiece> piece_at(const CoverPlace& place, int level,
                                                             CoverProbe& probe) const;
    [[nodiscard]] CoverCrown crown_at(const Vec3& corner, double radius, double water, double damp, const CoverLie& lie,
                                      int level) const;
    /// The radius it may stand up to over a column's ground.
    [[nodiscard]] double limit_over(const GroundColumn& ground) const;
    /// Does the cover fill a cell over a column's ground: of air, and no
    /// higher over it than it may stand (`limit`: limit_over())?
    [[nodiscard]] bool takes(double middle, double thick, const GroundColumn& ground, double limit) const;
    /// What the crowns at a column's corners put in a cell of it.
    [[nodiscard]] static std::optional<DeepMaterial> under_crowns(
        const std::array<CoverCrown, 4>& crowns, double middle, double thick, const GroundColumn& ground);
    /// Thickness of the cells of a level.
    [[nodiscard]] double thickness(int level) const { return std::ldexp(ball_.shell_thickness(), level); }

    const DeepBall& ball_;
    const DeepCover& cover_;
    const WaterLine& water_;
    int piece_level_ = -1;   ///< the coarsest level of the cover's pieces,
    int canopy_level_ = -1;  ///< and of its canopy
    /// The pieces grown last, and those before them: once this many cells
    /// are kept (piece_capacity_cells(): 8 million, some 70 MB, and more of
    /// cells finer than 0.64 m), the older half goes.
    std::size_t most_piece_cells_;
    static constexpr std::size_t kPiecePlaces = 400'000;
    using PieceMap = std::unordered_map<PieceKey, std::shared_ptr<const CoverPiece>, PieceHash>;
    mutable std::mutex pieces_mutex_;
    mutable PieceMap pieces_, older_pieces_;
    mutable std::size_t piece_cells_ = 0;
    mutable OneMaker<PieceKey, PieceHash> pieces_making_;
};

}  // namespace sphorex::terrain
