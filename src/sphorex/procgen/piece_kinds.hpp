// Sphorex procgen — what sets each of the library's kinds of pieces apart, in one
// table: its name, its design and, of some trees, how they are without their
// leaves and at other ages.
#pragma once

#include "piece_designs.hpp"

#include <optional>

namespace sphorex::procgen {

/// The boughs of a tree without leaves: how many, from where to where on the
/// trunk they leave it, how far out they go and how much they rise for each
/// metre out.
struct Boughs {
    int count = 0;
    double from = 0.0, to = 0.0, out = 0.0, rise = 1.0;
};

/// A mature tree without its leaves.
struct BareTree {
    Boughs boughs;  ///< `from` and `to` as shares of the trunk's height
    double over;    ///< its wood ends this much over its trunk (m)
    /// Its trunk is hidden in the leaves from low on: its wood, and the trunk
    /// that the shares are of, end at `over` (< 0) from the piece's height.
    bool hidden = false;
};

/// A broad-leaved tree or a pine past its prime.
struct OldShape {
    double trunk, thick;     ///< its height and its radius
    double out, tuft, tall;  ///< how far out the tufts are, their radius and half their height
    double low, high;        ///< from where to where over the trunk's top
    int tufts;
};

/// What the ages of a kind are made of.
struct Ages {
    terrain::DeepMaterial wood, leaves;
    double height;                ///< of a mature one, to the top of its crown (m)
    double wide;                  ///< the radius of its crown (m)
    bool cones;                   ///< the young are pointed cones
    /// None: the old are as the mature, as large as they get.
    std::optional<OldShape> old = {};
    bool thinned = false;         ///< or as a spruce: bare low down, under a dry top
    bool fronds = false;          ///< a palm: a tuft of fronds, first on the ground, then on its stem
};

/// How small and how large piece_design() draws them.
inline constexpr double kLeastSize = 0.85, kMostSize = 1.15;

struct KindData {
    PieceKind kind;
    const char* name;
    designs::Design design;
    std::optional<BareTree> bare = {};  ///< of those that shed their leaves
    std::optional<Ages> ages = {};
};

/// The design of one of the library's kinds, of a size (1, give or take) in place
/// of the one it would draw. Its other draws are those of piece_design().
[[nodiscard]] modelling::Piece design_of_size(const KindData& of, double size, Random& random);

/// That of a kind; null for one that is not the library's.
[[nodiscard]] const KindData* kind_data(PieceKind kind) noexcept;

}  // namespace sphorex::procgen
