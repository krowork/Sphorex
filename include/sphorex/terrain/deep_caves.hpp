// Sphorex terrain — the caves under the ground of a DeepTerrain.
//
// Under dry ground, in some regions, tunnels wind through the rock: the cells
// near where two fields of noise are both 0 (the line where their zero
// surfaces meet), wider where a third is high. They are air, from under a roof
// of rock down to some depth, but where the ground opens into them
// (entrances). The fields are taken at the points of a cubic lattice kStepM
// apart, the same for the whole ball, and interpolated within each cube, so a
// cell needs no noise of its own and a chunk only some hundreds of points; a
// cube whose corners are all far from a tunnel holds none, so its cells are
// not looked at. A chunk with caves takes some 13 ms with its halo, against 7
// without.
//
// Coarse levels have none: a tunnel is a few cells wide only at the finest
// levels (cells up to kCellM thick), and under the ground, out of the eye's
// way. So a chunk of a coarse level, or out of the regions, or under their
// depth, is still known to be all rock.
#pragma once

#include "sphorex/math_geo.hpp"
#include "sphorex/quad_grid.hpp"
#include "sphorex/terrain/deep_terrain_params.hpp"
#include "sphorex/terrain/noise.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace sphorex::terrain {

class DeepCaves {
public:
    /// Caves are only in cells this thick at most (m): of the finest levels.
    static constexpr double kCellM = 2.0;
    /// The fields are taken at the points of a cubic lattice this far
    /// apart (m), and interpolated within each cube.
    static constexpr double kStepM = 8.0;

    /// Those of a planet of this seed and radius of the sea level, whose
    /// cells of level 0 are `finest_m` thick. Throws std::invalid_argument
    /// for invalid parameters.
    DeepCaves(const DeepCaveParams& params, std::uint64_t seed, double sea_radius_m, double finest_m);

    [[nodiscard]] const DeepCaveParams& params() const noexcept { return params_; }
    /// The coarsest level with caves (-1: none).
    [[nodiscard]] int level() const noexcept { return level_; }
    /// Whether their regions reach any point of a quad (never wrong
    /// when they do).
    [[nodiscard]] bool may_reach(const SphericalQuad& quad) const;

    /// A cube of the caves' lattice, by its corner below.
    using Cube = std::array<std::int64_t, 3>;
    // For the cells of a column one after another, and the columns of a chunk:
    // what they share is found once.

    /// The caves' fields at the points of their lattice in a box of kSide
    /// on a side around the first asked for (those of a chunk), found once.
    struct Lattice {
        static constexpr std::int64_t kSide = 24;
        /// Places the box around a cube, if it is not yet.
        void place(const Cube& cube);
        /// The index of a cube in `cubes` (and of its corner below in
        /// `fields`); -1 unless all its corners are in the box.
        [[nodiscard]] std::ptrdiff_t cube_at(const Cube& cube) const;
        bool placed = false;
        std::array<std::int64_t, 3> origin{};
        std::vector<Vec3> fields;
        std::vector<bool> known;
        /// Of the cube at each point (its corner below): 0 not known yet, 1
        /// no tunnel in it as wide as any can be, 2 maybe.
        std::vector<std::uint8_t> cubes;
        NoiseCell region, entrance;  ///< of region() and entrance()
    };

    /// The caves in a column, found as its cells ask (inside()).
    struct Column {
        /// How wide the tunnels are (of DeepCaveParams::radius, for the
        /// region and the entrances), once known; 0: none, under water or
        /// out of the regions.
        double region = 0.0;
        double entrance = 0.0;
        bool known = false;
        /// The fields at the lattice's points, shared by the columns near
        /// each other (null: taken anew), and at the corners of the last cube
        /// a cell of the column was in.
        Lattice* lattice = nullptr;
        Cube cube{std::numeric_limits<std::int64_t>::min(), 0, 0};
        std::array<Vec3, 8> corners{};
        bool solid_cube = false;  ///< no tunnel anywhere in that cube
        /// The radii of the column well within that cube (a little less
        /// than it holds, so that a point between them is in it, rounded).
        double cube_low = 0.0;
        double cube_high = -1.0;
        double tunnel_m = 0.0;  ///< how wide the last tunnel that inside() found is
        Vec3 inverse;  ///< kStepM over each coordinate of the direction (0 for 0)
        bool inverse_known = false;
        /// Makes `at` the cube, and finds where the column towards `dir`
        /// crosses it.
        void cross(const Cube& at, const Vec3& dir);
    };
    /// Whether the column towards `dir` may have caves (in a region, under
    /// dry ground: `dry`, no sea, river or lake over it).
    [[nodiscard]] bool may_hold(Column& column, const Vec3& dir, bool dry) const;
    /// Whether a point of that column, `depth_m` under its ground, is in a
    /// cave.
    [[nodiscard]] bool inside(Column& column, const Vec3& dir, bool dry, double radius, double depth_m) const;

private:
    /// Moves a column to another cube: its corners (from the lattice,
    /// if the cube is in its box), and whether it may hold a tunnel.
    void enter_cube(Column& column, const Vec3& dir, const Cube& cube) const;
    /// The fields at the corners of a cube: from a lattice whose box holds
    /// it, or taken anew (null).
    void cube_corners(const Cube& cube, Lattice* lattice, std::array<Vec3, 8>& corners) const;
    /// The fields at a point of their lattice.
    [[nodiscard]] Vec3 fields(std::int64_t i, std::int64_t j, std::int64_t k) const;
    /// The regions' field and the entrances' at a direction.
    [[nodiscard]] double region(const Vec3& dir, NoiseCell* cell) const;
    [[nodiscard]] double entrance(const Vec3& dir, NoiseCell* cell) const;

    DeepCaveParams params_;
    double sea_radius_ = 0.0;  ///< m
    int level_ = -1;
    GradientNoise x_, y_, z_;  ///< the tunnels' fields, and the chambers'
    GradientNoise regions_;
};

}  // namespace sphorex::terrain
