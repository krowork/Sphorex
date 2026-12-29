// Sphorex procgen — the designs of the library's pieces (ground_pieces.hpp), one
// for each species, or for those that are nearly alike.
#pragma once

#include "sphorex/procgen/ground_pieces.hpp"

#include <optional>

namespace sphorex::procgen::designs {

/// What piece_design() draws for every piece, before its design draws the rest.
struct Draw {
    PieceKind kind;
    double size;  ///< 1, give or take
    double turn;  ///< about its foot (rad)
    double tall;  ///< as `size`, but more so: the trees of a wood are of many ages
    std::optional<double> heading;  ///< that a hedge runs along
};
using Design = modelling::Piece (*)(Random& random, const Draw& draw);

// The trees (tree_designs.cpp).
modelling::Piece giant_tree(Random& random, const Draw& draw);
modelling::Piece jungle_tree(Random& random, const Draw& draw);
modelling::Piece palm(Random& random, const Draw& draw);
modelling::Piece tree_fern(Random& random, const Draw& draw);
modelling::Piece banyan(Random& random, const Draw& draw);
modelling::Piece flowering_tree(Random& random, const Draw& draw);
modelling::Piece cecropia(Random& random, const Draw& draw);
modelling::Piece beech(Random& random, const Draw& draw);
modelling::Piece poplar(Random& random, const Draw& draw);
modelling::Piece pine(Random& random, const Draw& draw);
modelling::Piece larch(Random& random, const Draw& draw);
modelling::Piece oak(Random& random, const Draw& draw);
modelling::Piece birch(Random& random, const Draw& draw);
modelling::Piece spruce(Random& random, const Draw& draw);
modelling::Piece acacia(Random& random, const Draw& draw);
modelling::Piece baobab(Random& random, const Draw& draw);
modelling::Piece olive(Random& random, const Draw& draw);
modelling::Piece cypress(Random& random, const Draw& draw);
modelling::Piece stone_pine(Random& random, const Draw& draw);
modelling::Piece sequoia(Random& random, const Draw& draw);
modelling::Piece dragon_tree(Random& random, const Draw& draw);
modelling::Piece willow(Random& random, const Draw& draw);
modelling::Piece mangrove(Random& random, const Draw& draw);
modelling::Piece mountain_pine(Random& random, const Draw& draw);

// What is lower, and the stones and the ice (low_designs.cpp).
modelling::Piece bush(Random& random, const Draw& draw);
modelling::Piece dry_bush(Random& random, const Draw& draw);
modelling::Piece dwarf_shrub(Random& random, const Draw& draw);
modelling::Piece hedge(Random& random, const Draw& draw);
modelling::Piece fallen_log(Random& random, const Draw& draw);
modelling::Piece saguaro(Random& random, const Draw& draw);
modelling::Piece barrel_cactus(Random& random, const Draw& draw);
modelling::Piece termite_mound(Random& random, const Draw& draw);
modelling::Piece boulder(Random& random, const Draw& draw);
modelling::Piece standing_stones(Random& random, const Draw& draw);
modelling::Piece sandstone_arch(Random& random, const Draw& draw);
modelling::Piece sandstone_spire(Random& random, const Draw& draw);
modelling::Piece ice_blocks(Random& random, const Draw& draw);

}  // namespace sphorex::procgen::designs
