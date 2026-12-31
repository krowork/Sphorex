// Sphorex terrain — what stands on the ground of a DeepTerrain: trees,
// bushes, stones, laid over it in cells of their own.
//
// By how thick the cells of a level are:
//   * up to kPiecesM, pieces: each at a place of its own, the same at every
//     level, made of that level's cells (places(), grow()).
//   * up to kCanopyM, a canopy: a crown at each corner of the columns that
//     has one (canopy()), as a cell is by then as large as a tree.
//   * thicker, only the colour of the woods, on the top of the ground
//     (far_top()).
// Everything is a function of the place and the level alone, so chunks, their
// halos and single cells agree. The cover fills only air over the ground:
// never water nor caves.
//
// The functions may be called from several threads.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sphorex::terrain {

enum class DeepMaterial : std::uint8_t;

/// A cell of a piece: of a level's cells, by its column's path (at that
/// level's cell depth) and the first of its shells. Or `count` of them over
/// each other, of one material.
struct CoverCell {
    std::uint64_t path = 0;
    std::uint32_t shell = 0;
    std::uint8_t base = 0;
    DeepMaterial material{};
    std::uint16_t count = 1;

    friend bool operator==(const CoverCell&, const CoverCell&) = default;
};

/// Where a piece may stand: a quad of the sphere, and a point in it.
struct CoverPlace {
    std::uint64_t path = 0;
    std::uint8_t base = 0;
    std::uint8_t depth = 0;
    Vec3 foot;
};

/// How a place lies in the relief around it, the same at every level: what
/// sheds water and what gathers it, and which way it faces.
struct CoverLie {
    /// Over the mean of the ground some hundreds of metres around (m): under
    /// 0 in the hollows and the valleys.
    double over_m = 0.0;
    /// The slope over some hundred metres: up it, level, m per m.
    Vec3 slope;
};

/// The ground at a point (m over the sea level), and the water's surface
/// there (the sea's or higher).
struct CoverGround {
    double elevation_m = 0.0;
    double water_m = 0.0;
    /// How damp a river or a lake near keeps it (DeepWaters::Shape::damp).
    double damp = 0.0;
    /// Given to canopy() and far_top(), but level in cells too large for it
    /// to be told; a piece asks CoverProbe::lie() for it.
    CoverLie lie = {};
};

/// The bare ground, as the pieces look at it (DeepTerrain gives it).
class CoverProbe {
public:
    virtual ~CoverProbe() = default;
    [[nodiscard]] virtual CoverGround ground(const Vec3& dir, int level) = 0;
    /// How a place lies: level, unless the ground says otherwise.
    [[nodiscard]] virtual CoverLie lie(const Vec3& /*dir*/) { return {}; }
    /// Does the ground open into a cave there?
    [[nodiscard]] virtual bool hollow(const Vec3& dir) = 0;
};

/// The crown at a corner of a level's columns.
struct CoverCanopy {
    DeepMaterial material{};
    double height_m = 0.0;  ///< over the ground
};

class DeepCover {
public:
    static constexpr double kPiecesM = 4.0;
    static constexpr double kCanopyM = 15.0;

    virtual ~DeepCover() = default;
    /// The most anything stands over the ground, where that is at most
    /// `highest_m` over the sea level: what is over it is left out.
    [[nodiscard]] virtual double max_over_m(double highest_m) const = 0;
    /// The farthest a piece reaches from its place's foot, on the ground (m).
    [[nodiscard]] virtual double reach_m() const = 0;
    /// Adds the places whose pieces may reach within `angle` (rad) of a
    /// direction.
    virtual void places(const Vec3& centre, double angle, std::vector<CoverPlace>& out) const = 0;
    /// The cells of the piece at a place, in cells of a level of a ball,
    /// sorted by base, path and shell; none if nothing stands there.
    [[nodiscard]] virtual std::vector<CoverCell> grow(const DeepBall& ball, double sea_radius, const CoverPlace& place,
                                                      int level, CoverProbe& probe) const = 0;
    /// The crown at a corner, on this dry ground, if any.
    [[nodiscard]] virtual std::optional<CoverCanopy> canopy(const Vec3& corner, const CoverGround& ground) const = 0;
    /// What the top of dry ground looks like from far, itself `top`.
    [[nodiscard]] virtual DeepMaterial far_top(const Vec3& dir, const CoverGround& ground, DeepMaterial top) const = 0;
    /// Another once what grow() gives has changed (trees that shed their
    /// leaves): what was grown before is not used any more, and the chunks
    /// made with it are to be made again (ChunkStore::renew()).
    [[nodiscard]] virtual std::uint64_t version() const { return 0; }
    /// What it is and from what, in a line, for DeepEdits' ball.info.
    [[nodiscard]] virtual std::string name() const = 0;
};

}  // namespace sphorex::terrain
