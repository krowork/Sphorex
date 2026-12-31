// Sphorex procgen — the models of the pieces that a GroundCover stands on the
// ground, made once each and not again for every tree (not part of the public
// headers).
//
// There is one of each age of a tree, with its leaves and, if it sheds them,
// without; and a few of what has no ages (bushes, stones...). None is drawn a
// size: what sets a tree from another is its kind, its age and the way it is turned.
//
// A model is its solids (PieceShape), and, for balls of fine cells, those already
// in cells of a square grid of its own (PieceModel). In cells under kModelledM a
// piece is its model's cells, turned and laid over the columns of the ball: no
// solid is looked at. In larger ones a trunk is a single cell, which would break
// off between two grids that do not match: there the cells come from the solids,
// which are few cells.
#pragma once

#include "sphorex/procgen/piece_catalogue.hpp"
#include "sphorex/progress.hpp"
#include "sphorex/terrain/deep_cover.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace sphorex::procgen {

/// The solids of a piece as piece_cells() takes them.
struct PieceShape {
    modelling::Piece piece;  ///< with its leaves in clumps already, if they are to be
    bool leaf_gaps = false;
    std::uint64_t seed = 0;
};
[[nodiscard]] PieceShape piece_shape(modelling::Piece piece, std::uint64_t seed, bool leaf_gaps);

/// A piece in the cells of a square grid, whose middle cell its foot is in.
struct PieceModel {
    /// Cells over each other of a material.
    struct Run {
        std::int16_t from;  ///< the lowest, over the foot (under it: < 0)
        std::uint16_t count;
        terrain::DeepMaterial material;
        friend bool operator==(const Run&, const Run&) = default;
    };
    double cell = 0.0;    ///< how wide and thick they are (m)
    std::int32_t half = 0;  ///< columns to each side of the middle one
    std::vector<std::uint32_t> first;  ///< of each column's runs, by x and then y; and their end
    std::vector<Run> runs;

    [[nodiscard]] std::size_t across() const { return 2 * static_cast<std::size_t>(half) + 1; }
    friend bool operator==(const PieceModel&, const PieceModel&) = default;
};
[[nodiscard]] PieceModel piece_model(const PieceShape& shape, double cell);

/// The cells of a piece at a foot, as piece_cells(), turned by `turn` (rad): from
/// its solids,
[[nodiscard]] std::vector<terrain::CoverCell> shape_cells(const DeepBall& ball, const PieceShape& shape, const Vec3& foot,
                                                          double turn, int level);
/// or from its model, in runs.
[[nodiscard]] std::vector<terrain::CoverCell> model_cells(const DeepBall& ball, const PieceModel& model, const Vec3& foot,
                                                          double turn, int level);

/// Those of a catalogue. Its functions may be called from several threads.
class PieceModels {
public:
    /// Cells under this are taken from the models' (m).
    static constexpr double kModelledM = 0.4;
    /// The models' cells are not smaller than this (m): in smaller ones each
    /// is of several.
    static constexpr double kFinestM = 0.05;
    /// How many models there are of what has no ages.
    static constexpr std::uint64_t kShapes = 8;

    struct Key {
        PieceKind kind{};
        std::uint8_t which = 0;  ///< its TreeAge, or which of kShapes
        bool bare = false;
        friend auto operator<=>(const Key&, const Key&) = default;
    };

    /// For a ball whose finest cells are `cell_m` thick (0: not known, and no
    /// cells are taken from models). The catalogue must outlive it.
    PieceModels(const PieceCatalogue& pieces, double cell_m, bool leaf_gaps);

    /// That of a piece: for one without ages, one of kShapes by its seed.
    [[nodiscard]] static Key key_of(const GroundPiece& piece, PieceKind kind, TreeAge age, bool bare, std::uint64_t seed);
    /// The cells of one at a foot, sorted by base, path and shell.
    [[nodiscard]] std::vector<terrain::CoverCell> cells(const Key& key, const DeepBall& ball, const Vec3& foot, double turn,
                                                        int level) const;

    /// Makes those of all that grows, or reads them from `cache` (empty: from
    /// nowhere). Those not made here are made when first asked for. The
    /// catalogue's own pieces are never kept on disk: what they are made
    /// by is code of others.
    void prepare(const std::filesystem::path& cache, ProgressSpan progress) const;

private:
    struct Entry {
        std::once_flag shaped, modelled;
        std::shared_ptr<const PieceShape> shape;
        std::shared_ptr<const PieceModel> model;
    };
    [[nodiscard]] Entry& entry(const Key& key) const;
    [[nodiscard]] const PieceShape& shape_of(const Key& key, Entry& entry) const;
    [[nodiscard]] const PieceModel& model_of(const Key& key, Entry& entry) const;
    [[nodiscard]] std::vector<Key> all_that_grow() const;

    const PieceCatalogue& pieces_;
    double model_cell_ = 0.0;  ///< 0: no models
    bool leaf_gaps_;
    mutable std::mutex mutex_;
    mutable std::map<Key, std::unique_ptr<Entry>> entries_;
};

}  // namespace sphorex::procgen
