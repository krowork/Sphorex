// Sphorex terrain — rivers and lakes cut into the ground of a DeepTerrain.
//
// The waters are laid out by something that knows where they run (the
// planet's rivers model, in procgen: deep_waters()); here they are only
// shapes that change the ground and put water over it:
//   * A river is a chain of stretches, each a great circle arc from one
//     point to the next, with a width, a depth and a water level given at
//     even steps along it (which never rise downstream, but that is the
//     maker's). Within half its width of the arc the ground is cut down to
//     a bed under the level, deepest in the middle, and water fills it to
//     the level. Past the banks, where the river falls gently, a flat
//     floodplain a little over the level reaches out some widths of the
//     river (where it falls steeply, it narrows to nothing); past it a
//     valley's walls rise, gently at first and steeper further, so a river
//     through a hill runs in a valley or a gorge rather than a trench, and
//     one over a plain hardly changes it. Where the ground is lower than
//     the water, a levee next to the banks holds it in.
//   * A lake is a set of triangles of the tiling at some depth (columns of a
//     planet's grid), with a level: within them, wherever the ground lies
//     under the level there is water; around them, ground under the level
//     is raised to a shore that slopes down away from the lake.
// Rivers do not run straight: before a place is compared with the waters it
// is moved by a smooth noise (warp()), some hundreds of metres over waves of
// kilometres and less over shorter ones, so the arcs meander and the lakes'
// straight edges wander. The warp and the arcs are the cost of the waters:
// a chunk by a river took 14 ms to generate with its halo, against 8.6
// without them (elsewhere nothing changes), and by a small river the viewer
// drew 1 885 chunks in 4.4 ms of work a frame against 1 375 in 2.6, as the
// valley takes more.
//
// And a river winds within its floodplain as wide as it is: where a stretch
// follows on from another, its middle swings to the sides of the arcs in
// waves some 11 of its widths long, meander_widths of them out where it falls
// gently and not at all in a gorge, a little unevenly, and its banks come
// closer and go apart; the bank inside a bend rises to the floodplain as a
// gentle slope, the one outside at once. At its ends, where it meets another river, a lake or
// the sea, it is on its arc. Between two stretches the bisector of their
// arcs parts the places of one from those of the other, so the course goes
// on across it without a break.
//
// Levels of detail. A river narrower than a cell of a level is as wide as
// 2.3, and as deep as two, for cells up to 64 m: a coarse level
// still has a line of water along it (a cell wholly under the level, see
// DeepTerrain), so the river does not come and go with the distance. With
// larger cells a river is as it is: seen from that far, the narrow ones are
// gone (else, with cells of kilometres, they would be trenches kilometres
// deep, and no chunk under them all rock).
//
// Bounds. near() gives the waters that may change the ground at any point
// of a cap (as far from it as they reach, and as the warp moves a point),
// from an index of the tiling for the small caps of fine chunks (at depths
// 2 to 10, each made from the coarser one: 7 µs by a river on the Earth of
// grid.depth = 11);
// range() how low they may cut the ground there and how high they may raise
// it or their water, from the levels of the part of each river near it, so a
// DeepTerrain can still tell the chunks that are all of one material.
// widen() gives the same bounds joined to the ground's own. Under a coarse
// chunk there are thousands of rivers, nearly all with levels within the
// ground's bounds: those are passed over by their levels alone, and whole
// regions of them at once, from a tree of the rivers with the lowest and the
// highest level under each node.
#pragma once

#include "sphorex/terrain/noise.hpp"
#include "sphorex/types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace sphorex::terrain {

struct DeepWaterParams {
    /// The meanders: the longest wave of the warp, its amplitude, and the
    /// octaves under it (each half as long and meander_gain times as high).
    /// The warp must not fold the ground over itself: the sum over the
    /// octaves of kNoiseSlope times their amplitude over their wavelength
    /// must stay under 1 (0.81 by default). The rivers follow their valleys
    /// already: the meanders only wind them within them.
    double meander_wavelength_m = 6'000.0;
    double meander_m = 500.0;
    int meander_octaves = 5;
    double meander_gain = 0.35;
    /// A valley's walls reach this far past the floodplain's edge (the
    /// banks, without one), and as far again as the river is wide; they rise
    /// at wall_slope from it, steeper further out.
    double valley_m = 500.0;
    double wall_slope = 0.25;
    /// Between the banks and the walls, a flat floodplain up to half a
    /// river's depth over its level, as far out as floodplain_widths times the river
    /// is wide where it falls gently, narrower where it falls steeply: by
    /// half at floodplain_slope (m/m), and to a gorge in the mountains.
    double floodplain_widths = 10.0;
    double floodplain_slope = 0.002;
    /// How far to the sides of its arcs a gently falling river swings, in
    /// widths of it (0: not at all, and its banks are even).
    double meander_widths = 1.8;
    /// Next to the banks, ground under the water is raised to hold it, at a
    /// slope of 1, at most this far out (not in a lake at its level).
    double levee_m = 30.0;
    /// Around a lake, ground under its level is raised to a shore that drops
    /// at shore_slope, at most shore_m out.
    double shore_m = 1'500.0;
    double shore_slope = 0.08;

    friend bool operator==(const DeepWaterParams&, const DeepWaterParams&) = default;
};

/// A stretch of a river: an arc between two unit directions.
struct RiverStretch {
    Vec3 from;
    Vec3 to;
    double width_m = 0.0;  ///< from bank to bank (> 0)
    double depth_m = 0.0;  ///< in the middle, under the level (> 0)
    /// The level of the water over the sea level (m), at even steps from
    /// `from` (first) to `to` (last); at least two.
    std::vector<double> levels_m;
    /// The first stretch of a river that rises at `from`: its water grows
    /// from nothing there to width_m and depth_m at `to`, as its discharge
    /// would (width as its square root, depth as its power 0.4, the
    /// discharge growing evenly along it), and its valley with it, so the
    /// river begins in a point rather than in a half disc of its width.
    bool head = false;
};

/// A lake: triangles of the tiling at `depth` (their surface_index()), and
/// the level of its water over the sea level (m).
struct LakeArea {
    int depth = 0;
    std::vector<std::uint64_t> cells;  ///< sorted
    double level_m = 0.0;
};

/// The rivers and lakes of a DeepTerrain (see the top of this header). Its
/// functions may be called from several threads.
class DeepWaters {
public:
    /// What the waters make of a place.
    struct Shape {
        double ground_m = 0.0;  ///< the ground, over the sea level
        /// The surface of the water over it (m over the sea level), or
        /// -infinity for none.
        double water_m = -std::numeric_limits<double>::infinity();
        /// How damp the nearest bank or shore keeps the ground, for what
        /// grows there: 1 by the water, down to 0 kDampM from it or
        /// kDampOverM over its level. The same at every level of detail, but
        /// for cells wider than kDampM, where it fades with the share of
        /// them it takes.
        double damp = 0.0;
        /// How deep a river is there as it is, not as deep as a coarse cell
        /// makes it (nor than the ground under it before): 0 at its banks;
        /// under 0 for none, or in a lake.
        double river_m = -1.0;
    };
    static constexpr double kDampM = 300.0;
    static constexpr double kDampOverM = 15.0;

    /// `radius_m`: of the sea level, to turn metres into angles. `name`: a
    /// line of where the waters come from, for DeepEdits' ball.info (a hash
    /// of the waters is added). Throws std::invalid_argument for invalid
    /// parameters, stretches or lakes.
    DeepWaters(std::vector<RiverStretch> rivers, std::vector<LakeArea> lakes, double radius_m,
               const DeepWaterParams& params = {}, std::uint64_t seed = 0, const std::string& name = "waters");

    [[nodiscard]] const std::vector<RiverStretch>& rivers() const noexcept { return rivers_; }
    [[nodiscard]] const std::vector<LakeArea>& lakes() const noexcept { return lakes_; }
    [[nodiscard]] const DeepWaterParams& params() const noexcept { return params_; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }

    /// Where a unit direction is moved before it is compared with the waters.
    [[nodiscard]] Vec3 warp(const Vec3& dir) const;
    /// The cells of the lattice of the warp's noises (those of its three
    /// noises in the lanes of each octave), kept from one point to the next
    /// near it.
    using WarpCells = NoiseCells;
    /// The same, to the bit, keeping them.
    [[nodiscard]] Vec3 warp(const Vec3& dir, WarpCells& cells) const;
    /// The direction warp() moves to `dir`, within a centimetre.
    [[nodiscard]] Vec3 unwarp(const Vec3& dir) const;
    /// The most warp() moves a direction (m).
    [[nodiscard]] double warp_bound_m() const noexcept { return warp_bound_m_; }

    /// The waters that may change anything within `angle` (radians) of a
    /// unit direction, for cells `cell_m` wide: indices for shape() and
    /// range(), appended to `out`.
    void near(const Vec3& centre, double angle, double cell_m, std::vector<std::uint32_t>& out) const;
    /// What the waters in `near` (from near(), for a cap holding `dir`) make
    /// of the ground at `dir`, `ground_m` high, for cells `cell_m` wide.
    /// `layers_from_m`, if finite: the height over the sea level (m) of a
    /// boundary between the layers of the cells, each `cell_m` thick. A
    /// river's water fills them up to the top of a layer, in steps down the
    /// river, and its bed then lies under that top rather than under its
    /// level (for cells up to 64 m), so the steps are all alike.
    [[nodiscard]] Shape shape(const Vec3& dir, double ground_m, double cell_m,
                              std::span<const std::uint32_t> near, WarpCells* cells = nullptr,
                              double layers_from_m = std::numeric_limits<double>::quiet_NaN()) const;
    /// How the water of the rivers in `near` (as shape()'s) runs at `dir`:
    /// down their winding course, along the ground (m/s), slower by the banks
    /// and where they fall gently. Where two meet, between both. 0 out of
    /// them, and past their ends; a lake's own stillness is not looked at.
    [[nodiscard]] Vec3 flow(const Vec3& dir, double cell_m, std::span<const std::uint32_t> near) const;
    /// How low the waters in `near` (from near() for the same cap) may cut
    /// the ground within `angle` of `centre`, and how high they may raise it
    /// or their water (m over the sea level); {+inf, -inf} for none.
    [[nodiscard]] std::pair<double, double> range(const Vec3& centre, double angle,
                                                  std::span<const std::uint32_t> near, double cell_m) const;
    /// Widens bounds of the ground (`low` to `high`, m over the sea level) by
    /// range() of the waters near() gives for the cap: the same, to the bit,
    /// without looking at those whose levels lie within the bounds already.
    void widen(const Vec3& centre, double angle, double cell_m, double& low, double& high) const;

private:
    struct Cap {
        Vec3 centre;
        double angle = 0.0;  ///< of the shape itself, without its reach
    };
    /// A great circle arc from `a`, ready to measure: its plane's normal,
    /// the direction along it at `a`, and its angle.
    struct GreatArc {
        Vec3 a;
        Vec3 normal;
        Vec3 along;
        double angle = 0.0;
        [[nodiscard]] static GreatArc between(const Vec3& a, const Vec3& b);
        /// Angle of a point off the arc, and how far along it (radians,
        /// clamped).
        [[nodiscard]] std::pair<double, double> off(const Vec3& p) const;
    };
    /// A stretch, ready to measure.
    struct Arc {
        GreatArc path;
        /// The lowest and highest level of each kBlock levels in a row.
        std::vector<std::pair<double, double>> blocks;
    };
    /// Levels in a block of Arc::blocks.
    static constexpr std::size_t kBlock = 32;
    /// How a stretch goes on from the one before and into the next.
    struct Bend {
        Vec3 from, to;  ///< the ways across which its places end, at its ends
        bool goes_on_from = false, goes_on_to = false;  ///< whether another takes over there
        /// At its ends: the swing (m), its phase, how fast that goes along the
        /// river (1/m; the mean of both stretches' there), and how uneven its
        /// banks are.
        std::array<float, 2> swing{}, rate{}, uneven{};
        std::array<double, 2> phase{};
    };
    /// Where a place is in a stretch: whether it is among its places, how far
    /// from the river's middle (m), how far down the arc, from 0 to 1, and how
    /// wide the river is there for its width.
    struct Across {
        bool within = true;
        double x = 0.0;
        double t = 0.0;
        double wide = 1.0;
        double beach = 0.0;  ///< how far its bank takes to rise to the floodplain, in widths
    };
    /// Where a place is by the winding course of a stretch that has one
    /// (bends_): how far down it from 0 to 1, its swing (m) and the phase of
    /// that there, and how far the place is from its middle, to the side of
    /// the arc's normal (m).
    struct Course {
        double t = 0.0, swing = 0.0, phase = 0.0, from_middle = 0.0;
    };
    [[nodiscard]] Course course(std::uint32_t i, const Vec3& p, double after, double before) const;
    /// How far from the middle of a stretch a place is, as Course has it, or
    /// from its arc if it does not wind.
    [[nodiscard]] double aside(std::uint32_t i, const Vec3& p) const;
    [[nodiscard]] Across across(std::uint32_t i, const Vec3& p, double x, double s) const;
    /// The levels of some waters: the lowest of their rivers' and the deepest
    /// of those, and the highest of them all.
    struct Extent {
        double least = std::numeric_limits<double>::infinity();
        double most = -std::numeric_limits<double>::infinity();
        double deepest = 0.0;
        void add(const Extent& other) {
            least = std::min(least, other.least);
            most = std::max(most, other.most);
            deepest = std::max(deepest, other.deepest);
        }
        /// Whether any of them could widen bounds, wherever it is.
        [[nodiscard]] bool may_widen(double cell_m, double low, double high) const;
    };
    /// Waters looked at together: up to kUnit stretches of a course one after
    /// the other, or a lake. Its cap holds theirs, and none reaches farther
    /// from its own than `widest`.
    struct Unit {
        Cap cap;
        std::uint32_t first = 0;  ///< its waters, [first, end)
        std::uint32_t end = 0;
        std::uint32_t widest = 0;
        double floodplain_m = 0.0;  ///< the widest of theirs
        Extent extent{};
    };
    static constexpr std::uint32_t kUnit = 16;
    /// A node of the tree over the units, for the caps too wide for an
    /// index: up to kGroup units near one another, or nodes of them. None
    /// reaches farther from its cap than a river as wide as the widest, with
    /// the widest floodplain, or a lake.
    struct Node {
        Cap cap;
        std::uint32_t first = 0;  ///< [first, end) of tree_units_ (a leaf) or of tree_
        std::uint32_t end = 0;
        bool leaf = false;
        double width_m = 0.0;
        double floodplain_m = 0.0;
        Extent extent{};
    };
    static constexpr std::uint32_t kGroup = 8;
    /// An index: for each triangle of the tiling at `depth`, the units that
    /// may reach a cap of up to `margin_m` around any point of it, for cells
    /// up to `cell_m`.
    struct Index {
        int depth = 0;
        double margin_m = 0.0;
        double cell_m = 0.0;
        std::vector<std::vector<std::uint32_t>> waters;  ///< units, by surface_index()
    };
    /// A lake, ready to measure: its cap, and its edges to the land around.
    struct Lake {
        Cap cap;
        std::vector<GreatArc> edges;
        std::vector<std::uint64_t> edge_cells;  ///< the cell of each edge (its surface_index())
    };
    /// The edges of a lake near each triangle of the tiling at `depth`: those
    /// of the triangles that share a vertex with it, which are all within
    /// `margin` (radians) of it, as long as no others are.
    struct LakeIndex {
        int depth = 0;
        double margin = 0.0;
        std::vector<std::uint64_t> triangles;  ///< sorted, by surface_index()
        std::vector<std::uint32_t> first;      ///< of each triangle's edges in `edges`, and the end
        std::vector<std::uint32_t> edges;
        /// The lake's edges by the triangle they lie in, and its cap: for
        /// places farther than the margin, whose triangle's edges may not be
        /// all those near enough.
        std::vector<Cap> groups;
        std::vector<std::uint32_t> group_first;  ///< of each group's edges in `group_edges`, and the end
        std::vector<std::uint32_t> group_edges;
        /// The triangles wholly within the lake, sorted: one without edges
        /// near it is wholly within it or out of it.
        std::vector<std::uint64_t> full;
    };

    /// The parts of the constructor: a stretch's arc and a lake's edges
    /// (checking them), the indices, and the hash of the waters for name().
    [[nodiscard]] static Arc make_arc(const RiverStretch& r);
    [[nodiscard]] static Lake make_lake(const LakeArea& lake);
    [[nodiscard]] LakeIndex make_lake_index(const LakeArea& area, const Lake& lake) const;
    void build_indices();
    void build_tree();
    [[nodiscard]] Extent extent_of(std::uint32_t i) const;
    /// The units of the finest index that holds all those that may reach a
    /// cap; nullptr if none does.
    [[nodiscard]] const std::vector<std::uint32_t>* indexed(const Vec3& centre, double angle, double cell_m) const;
    /// The units within reach of a cap, among some (all for nullptr): those
    /// that may hold a water near() would give.
    void units_near(const Vec3& centre, double angle, double cell_m, const std::vector<std::uint32_t>* among,
                    std::vector<std::uint32_t>& out) const;
    /// near() among the waters of some units (all for nullptr).
    void near_among(const Vec3& centre, double angle, double cell_m, const std::vector<std::uint32_t>* among,
                    std::vector<std::uint32_t>& out) const;
    /// Whether a unit may reach within `angle` of `centre`.
    [[nodiscard]] bool unit_reaches(std::uint32_t u, const Vec3& centre, double angle, double cell_m) const;
    /// Whether a water may, for cells of up to kWidestCellM.
    [[nodiscard]] bool water_reaches(std::uint32_t i, const Vec3& centre, double angle, double cell_m) const;
    /// range() of one water near the cap, added to bounds.
    void widen_by(std::uint32_t i, const Vec3& centre, double angle, double cell_m, double& low, double& high) const;
    /// How far from its arcs a unit's shapes may reach (m).
    [[nodiscard]] double unit_reach_m(std::uint32_t u, double cell_m) const;
    /// How gently each stretch falls at its ends (1 on the flat, 0 in a
    /// gorge), each the mean of its own fall and that of the stretch it
    /// meets there; and how far its floodplain reaches at most. And how each
    /// bends.
    void find_floodplains();
    void find_bends(const std::vector<std::uint32_t>& next, const std::vector<std::uint32_t>& up,
                    const std::vector<std::uint32_t>& inflows);
    /// How gently river i falls `s` along its arc (radians).
    [[nodiscard]] double gentle_at(std::uint32_t i, double s) const;
    [[nodiscard]] std::uint64_t hash(std::uint64_t seed) const;
    /// warp(), keeping the cells of its noises in `cells` if given.
    [[nodiscard]] Vec3 warp_with(const Vec3& dir, WarpCells* cells) const;
    [[nodiscard]] double half_width(const RiverStretch& r, double cell_m) const;
    [[nodiscard]] static double half_width(double width_m, double cell_m);
    /// How deep a river's bed is in its middle, under its level.
    [[nodiscard]] static double bed_depth(const RiverStretch& r, double cell_m);
    [[nodiscard]] static double bed_depth(double depth_m, double cell_m);
    /// How far from a river's arc its shapes reach (m), for cells `cell_m`.
    [[nodiscard]] double reach_m(std::uint32_t i, double cell_m) const;
    /// reach_m() of a river this wide with a floodplain this wide.
    [[nodiscard]] double river_reach_m(double width_m, double floodplain_m, double cell_m) const;
    /// The level of river i `s` along its arc (radians).
    [[nodiscard]] double level_at(std::uint32_t i, double s) const;
    /// The lowest and highest of river i's levels [first, end); {+inf, -inf}
    /// for none.
    [[nodiscard]] std::pair<double, double> levels_between(std::uint32_t i, std::size_t first, std::size_t end) const;
    /// Angle of a point from a lake's edges, and whether it is within it
    /// (warped or not, as the point is). The angle is the exact one if it is
    /// no more than `limit`, else one over it.
    [[nodiscard]] std::pair<double, bool> from_lake(std::size_t lake, const Vec3& p, double limit) const;

    std::vector<RiverStretch> rivers_;
    std::vector<LakeArea> lakes_;
    double radius_m_ = 0.0;
    DeepWaterParams params_;
    std::string name_;
    GradientNoise wx_, wy_, wz_;
    std::vector<Vec3> warp_shifts_;  ///< octave_shift() of each octave of the warp
    double warp_bound_m_ = 0.0;
    std::vector<Cap> caps_;  ///< rivers, then lakes
    std::vector<Unit> units_;  ///< in the order of their waters
    std::vector<std::array<double, 2>> gentle_;  ///< by river, at its from and to
    std::vector<double> floodplain_m_;           ///< by river, the widest along it
    std::vector<std::uint32_t> unit_of_;  ///< by water
    std::vector<Arc> arcs_;
    std::vector<Bend> bends_;  ///< by river; empty without meander_widths
    std::vector<std::vector<GreatArc>> lake_edges_;  ///< by lake
    std::vector<LakeIndex> lake_indices_;            ///< by lake
    std::vector<Index> indices_;  ///< the finest first
    std::vector<std::uint32_t> tree_units_;  ///< the units, those near one another together
    std::vector<Node> tree_;                 ///< the leaves first, the root last
};

}  // namespace sphorex::terrain
