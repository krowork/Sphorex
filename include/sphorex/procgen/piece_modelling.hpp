// Sphorex procgen — what the pieces that stand on the ground are modelled
// with (ground_pieces.hpp): solids, stems and their materials. Everything is in
// metres from the foot: x and y on the ground, z up.
//
// The cells are some 0.9 m thick at best and take the corners of the grid
// within a solid: one thinner than some 2 m may fall between them, and what
// is left hanging in the air is dropped. A trunk is better a stem, which
// is a column of cells, or as many side by side as make kStemM in thinner ones.
#pragma once

#include "sphorex/random.hpp"
#include "sphorex/terrain/deep_material.hpp"
#include "sphorex/types.hpp"

#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

namespace sphorex::procgen::modelling {

inline constexpr double kTurn = 2.0 * std::numbers::pi;

/// Of a place: x and y on the ground, z over the foot (m).
using Field = std::function<double(const Vec3&)>;

/// How wide a stem is (m), or a cell if they are wider.
inline constexpr double kStemM = 0.9;

/// Farther than anything of a piece (m).
inline constexpr double kFar = 1e9;

/// Where a trunk is at each height, over the ground from its foot: x and y
/// alone, z is 0 (its top is at path(h) + {0, 0, h}).
/// It leans under 0.6 m per metre, or its coarse cells would part.
using Path = std::function<Vec3(double)>;

/// A solid, or several together: a field that is how far a place is within
/// it (m, about; out of it, < 0), and a box around it, out of which the field
/// is not asked for.
struct Solid {
    Field field;
    std::vector<Solid> all;  ///< instead of a field
    Vec3 low{-kFar, -kFar, -kFar};
    Vec3 high{kFar, kFar, kFar};
    /// Half of how thick it is (m), if that is less than cells may be: in
    /// those it is taken as thick as they need, about the same middle.
    double thin = 0.0;
    /// Leaves in a shape of their own (cones, fronds): leafy() leaves it as it is.
    bool shaped = false;

    Solid() = default;
    /// Round the foot's vertical, no farther out than `wide` nor higher
    /// than `tall`.
    explicit Solid(Field f, double wide = kFar, double tall = kFar)
        : field(std::move(f)), low{-wide, -wide, -kFar}, high{wide, wide, tall} {}
    Solid(Field f, const Vec3& low_corner, const Vec3& high_corner)
        : field(std::move(f)), low(low_corner), high(high_corner) {}

    explicit operator bool() const { return static_cast<bool>(field) || !all.empty(); }

    /// Is a place in it, or within about `out` of it? (The flattest ellipsoid
    /// is some kFlat times as wide as high: its field changes as much slower
    /// along its width.)
    [[nodiscard]] bool holds(const Vec3& p, double out) const;
    /// How far within it a place is (m), by the way its field changes there.
    [[nodiscard]] double depth(const Vec3& p) const;
    /// Whether holds() may be true at any height over a place on the ground,
    /// and at a height over any place.
    [[nodiscard]] bool may_hold_over(double x, double y, double out) const {
        const double m = kFlat * out;
        return !(x < low.x - m || x > high.x + m || y < low.y - m || y > high.y + m);
    }
    [[nodiscard]] bool may_hold_at(double z, double out) const {
        const double m = kFlat * out;
        return !(z < low.z - m || z > high.z + m);
    }

private:
    static constexpr double kFlat = 3.2;
};

/// Something of one material: a solid, or a stem.
struct Part {
    terrain::DeepMaterial material = terrain::DeepMaterial::Rock;
    Solid solid;  ///< none for a stem
    /// A stem: kStemM wide round the foot, from z0 to z1.
    double z0 = 0.0, z1 = 0.0;
    /// A stem that bends: it goes from a column to the next after it. None:
    /// straight up.
    Path path;
    /// A stem that is a fork of another: not in the coarsest cells.
    bool fork = false;
    /// Within the leaves, seen only through the gaps between them: in the
    /// cells no wider than a stem alone, as coarser ones are as wide as a narrow crown.
    bool inner = false;
    /// Goes on down under the foot as it is there.
    bool rooted = false;
    /// What its cells under the air hold instead, if anything, in this share
    /// of its columns.
    std::optional<terrain::DeepMaterial> cap;
    double cap_share = 1.0;
    /// Or, if given, where this is over 0.
    Field cap_where;
};

/// A tree, a stone...: of two parts in a cell, the one that fills more of it
/// has it.
struct Piece {
    std::vector<Part> parts;
    double reach = 1.0;   ///< all of it is within this of the foot, on the ground (m)
    double height = 1.0;  ///< and under this (m)
    /// A stem of the first part's material this high (m) in coarser cells,
    /// which could miss its trunk; 0: none.
    double trunk = 0.0;
    Path path = {};  ///< of that stem; none: straight up
};

[[nodiscard]] Solid ellipsoid(const Vec3& centre, const Vec3& radii);
/// A rod between two points, of a radius at each.
[[nodiscard]] Solid rod(const Vec3& a, const Vec3& b, double ra, double rb);
/// A solid round the foot's vertical, of a radius by its height, `wide` at
/// most.
template <class Radius>
[[nodiscard]] Solid turned(double wide, Radius radius) {
    return Solid([radius](const Vec3& p) { return radius(p.z) - std::sqrt(p.x * p.x + p.y * p.y); }, wide);
}

/// The same round a path, which goes no farther than `lean` from the foot.
template <class Radius>
[[nodiscard]] Solid turned_along(const Path& path, double lean, double wide, Radius radius) {
    return Solid([=](const Vec3& p) {
        const Vec3 middle = path(p.z);
        return radius(p.z) - std::hypot(p.x - middle.x, p.y - middle.y);
    }, wide + lean);
}
/// Several as one.
[[nodiscard]] Solid all_of(std::vector<Solid> solids);
/// A block cut by planes, each at a distance from its middle.
[[nodiscard]] Solid cut_block(const Vec3& c, std::vector<std::pair<Vec3, double>> planes);
/// A crown: an ellipsoid with a dome over it and lumps around.
[[nodiscard]] Solid crown(Random& random, const Vec3& c, const Vec3& r, int lumps, double lump);
/// A stone: a block cut by planes all around, its foot in the ground.
[[nodiscard]] Solid stone(Random& random, const Vec3& c, const Vec3& r);
/// How the boughs of a conifer are.
struct BoughShape {
    double apart = 1.15;  ///< from a whorl of them to the next, low down (m)
    double boughs = 9.0;  ///< in a whorl, where they are 4 m long
    double droop = 0.5;   ///< how much the lowest hang for each metre out
    double heart = 0.4;   ///< the share of their length that is closed, round the trunk
};
/// The crown of a conifer from z0 to z1, pointed, `wide` low down: boughs in
/// whorls round the trunk, flat and with twigs along their edges.
[[nodiscard]] Solid conifer(Random& random, double z0, double z1, double wide, const BoughShape& shape = {});
/// The plumes of leaves of a crown.
struct PlumeShape {
    double length = 2.4, thick = 0.5;  ///< from end to end, and the radius of one (m)
    bool hang = false;                 ///< their tips down, not up
    double heart = 0.5;                ///< the share of the crown's radius that is closed, round the trunk
    double apart = 0.8;                ///< from one to the next over it, in their length: the more, the more gaps
};
/// A crown from z0 to z1 of plumes of leaves that leave the trunk upwards, or
/// hang, out to a radius by the height, `wide` at most.
[[nodiscard]] Solid plumes(Random& random, double z0, double z1, double wide, const std::function<double(double)>& radius,
                           const PlumeShape& shape = {});
struct FrondShape {
    double length = 4.2, half_wide = 0.6;  ///< m
    double highest = 1.3, lowest = -0.35;  ///< how the youngest and the oldest leave the stem, over the level (rad)
    double bend = 1.35;                    ///< how much they turn down on their way (rad)
};
/// Fronds from the top of a stem, the young ones upright and the old ones
/// hanging: each a blade that arches down, folded along its middle, with its
/// edges cut into leaflets.
[[nodiscard]] Solid fronds(Random& random, const Vec3& top, int count, const FrondShape& shape);
/// A crown of clumps of leaves some 2 m wide with gaps between them, in the
/// outline of a smooth one, and closed deep within. They are solids in metres,
/// none smaller than cells of 0.6 m can show: the same crown whatever
/// the cells it is taken in.
/// It is of a tree, whose wood holds it: what does not touch the wood is joined
/// to what does.
[[nodiscard]] Solid leafy(const Solid& smooth, const Piece& tree, std::uint64_t seed);

/// The place at an angle (rad) and a distance from the foot's vertical.
[[nodiscard]] Vec3 around(double angle, double radius, double z);
/// A trunk `h` high that leans `lean` out at its top, most of it near the
/// foot if `early` is over 1, and sways `sway` to a side on its way, through
/// `bows` bows.
[[nodiscard]] Path bent(double h, double angle, double lean, double early = 1.0, double sway = 0.0, double bows = 1.0);
/// Where snow lies on a tree `height` high (Part::cap_where): in drifts some
/// metres wide, more on the side the wind brought it to and towards the top,
/// and more on some trees than on others.
[[nodiscard]] Field drifts(Random& random, double height);

/// A straight stem, from z0 (0: rooted) to z1.
[[nodiscard]] Part stem(terrain::DeepMaterial material, double z0, double z1);
/// A trunk that goes on within the leaves (Part::inner), from z0 to z1. It goes
/// before them in Piece::parts, for its cells to be its own.
[[nodiscard]] Part inner_stem(terrain::DeepMaterial material, double z0, double z1);
/// One from the ground that bends.
[[nodiscard]] Part bent_stem(terrain::DeepMaterial material, double z1, Path path, bool fork = false);
[[nodiscard]] Part part(terrain::DeepMaterial material, Solid solid, bool rooted = false,
                        std::optional<terrain::DeepMaterial> cap = {}, double cap_share = 1.0);

}  // namespace sphorex::procgen::modelling
