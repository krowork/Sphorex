// Sphorex terrain — the cells that fall once an edit leaves them with nothing
// to hold them up: one, a wall, a whole tree.
//
// They fall straight down, each along its own column of triangles, so that
// they are cells of the ball again wherever they stop, as they were: their
// contents and their shapes. While they fall they are a FallingPiece, in no
// cell; who draws it puts it where it is by now (FallingPiece::fallen).
//
// What holds what. Cells hold each other up where they are joined
// (cell_bond.hpp): through the sides in which they touch, and over and under.
// Those of leaves (is_foliage()) are light: they hold up no more than other
// leaves, as the crowns of a wood touch and a tree cut down would else hang
// from the next. The others are firm. After an edit, the firm
// cells beside what it opened are followed, the lowest first, through the firm
// ones they are joined to: if the way gets kDeep cells under where it began, to
// a sea's ice or to more than kMostCells, they are held; if it ends before,
// all of them are loose. With them go the leaves nearer to them than to
// anything firm that stands, up to kLeafReach cells away. Leaves joined to
// nothing firm fall by themselves.
//
// Falling. A piece speeds up as gravity has it, slower through water, and
// stops where one of its firm cells would go into another, or where it
// floats, by what its cells weigh (cell_weight()). It goes through leaves,
// and those in its way are gone; its own are lost where they end in something
// firm. One of leaves alone stops at anything.
//
// Trees. One cut down (its firm cells mostly of wood, and taller than wide)
// does not stay upright where it stops: it turns over the edge of what it
// stands on, away from who watches (keep_from()) and to where it leans and has
// the most room, faster and faster, until a firm cell of it would go into
// another. There it is made of the ball's cells anew (turned_cells()), each with
// the shape that fills best what the turned tree has in it (what is left of a
// slope of the ground is filled by the tree too, CellFill::rest); those may be some
// more or fewer than before, but hold together. Then it is looked at as
// after any edit, and what lies on nothing falls the rest of the way.
//
// The search is made a part at a time (search()), so that a frame stays short
// with the largest trees; an edit meanwhile begins it again.
#pragma once

#include "sphorex/cell_shape.hpp"
#include "sphorex/deep_ball.hpp"
#include "sphorex/terrain/cell_bond.hpp"
#include "sphorex/terrain/deep_edits.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <queue>
#include <set>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sphorex::terrain {

/// What a cell of these contents weighs, that of water being 1: under it, it
/// floats.
[[nodiscard]] double cell_weight(std::uint8_t contents) noexcept;

/// How far something has turned about an axis through a point.
struct Turn {
    Vec3 pivot;
    Vec3 axis;           ///< unit; it turns as a right hand's fingers about it
    double angle = 0.0;  ///< radians
    double speed = 0.0;  ///< radians a second

    /// Where a point goes, turned by an angle.
    [[nodiscard]] Vec3 turned(const Vec3& point, double by) const;
};

/// Cells that fall together.
struct FallingPiece {
    struct Part {
        DeepCellId cell;  ///< where it was
        std::uint8_t contents = 0;
        CellShape shape = CellShape::Normal;
        std::uint8_t rest = kRestAsBeside;  ///< CellFill::rest

        [[nodiscard]] CellFill fill() const noexcept { return {contents, shape, rest}; }
    };
    std::uint64_t number = 0;  ///< of its own
    std::vector<Part> parts;
    double fallen = 0.0;  ///< cells down from where it was
    double speed = 0.0;   ///< m/s down
    /// How far down it is known to have room, in cells: it stands there if
    /// it has none farther.
    std::uint32_t room = 0;
    /// Of a tree turning over, once it has come down as far as it had room:
    /// from there.
    std::optional<Turn> turn;
    /// Stopped after it turned over, the cells it is in.
    std::vector<Part> landed;

    /// A cell of the ball some cells down.
    [[nodiscard]] static DeepCellId down(DeepCellId cell, std::uint32_t cells) noexcept {
        cell.shell -= cells;
        return cell;
    }

private:
    friend class CellFall;
    std::vector<DeepCellId> soles_;  ///< its cells that would meet others first
    double weight_ = 0.0;
    bool light_ = false;  ///< of leaves alone
    /// How it turns over.
    struct Tipping {
        std::vector<Vec3> firm;  ///< the middles of its firm cells that may meet others
        Vec3 middle;             ///< of its weight
        double inertia = 0.0;    ///< about the axis, over its weight (m²)
        double reach = 0.0;      ///< of the farthest of them from the axis (m)
        /// Until it is known where to: each way it may go, and the best so far.
        std::size_t tried = 0;
        double best = 0.0;
        std::optional<Turn> way;
    };
    std::optional<Tipping> tipping_;
};

/// The cells of the ball that a piece fills turned by so much from where it
/// came down to (FallingPiece::room), each with the shape that fits best, and
/// its leaves in what that leaves.
[[nodiscard]] std::vector<FallingPiece::Part> turned_cells(const DeepBall& ball, const FallingPiece& piece,
                                                           const Turn& turn);
/// Does a shape fill most of the rest of another?
[[nodiscard]] bool fills_rest(CellShape shape, CellShape of);

/// The cells that an edit may have let loose, and those falling, over cells
/// that it reads and writes through functions. For one thread.
class CellFall {
public:
    /// What a cell of the ball holds and its shape.
    using Read = std::function<CellFill(const DeepCellId&)>;
    using Write = std::function<void(std::span<const CellEdit>)>;

    /// The ball must outlive it.
    CellFall(const DeepBall& ball, Read read, Write write);

    /// Cells were edited: what those now open held up may be loose, and those
    /// now with a slope and what they touched before.
    void edited(std::span<const DeepCellId> cells);
    /// Looks for what is loose, through `most` cells at most, and lets it
    /// fall. Returns the cells it left (now of air).
    std::vector<DeepCellId> search(std::size_t most);
    /// Is there nothing to look at?
    [[nodiscard]] bool searched() const noexcept { return firm_seeds_.empty() && leaf_seeds_.empty() && !looking_; }

    /// Trees fall away from here, if they may: from who is looking.
    void keep_from(const std::optional<Vec3>& place) { watcher_ = place; }

    /// Has the pieces fall for some seconds. Returns those that stopped, each
    /// `fallen` a whole number of cells, or `landed`, whose cells are written.
    std::vector<FallingPiece> step(double seconds);
    [[nodiscard]] const std::vector<FallingPiece>& falling() const noexcept { return falling_; }
    /// Nothing falls, nor may be about to.
    [[nodiscard]] bool still() const noexcept { return searched() && falling_.empty(); }
    /// Has all that is loose, or may be, fall and stop at once.
    void settle();

    static constexpr double kGravity = 9.81;      ///< m/s²
    static constexpr double kMostSpeed = 40.0;    ///< m/s, through the air
    static constexpr double kWaterSpeed = 3.0;    ///< m/s
    static constexpr std::uint32_t kDeep = 64;
    static constexpr std::size_t kMostCells = 8192;
    static constexpr int kLeafReach = 12;
    static constexpr double kTreeM = 4.0;     ///< lower than this, it stays upright (m)
    static constexpr double kMostTurn = 2.0;  ///< radians: down a slope

private:
    /// The lowest first, and those alike in an order of their own.
    struct Lowest {
        bool operator()(const DeepCellId& a, const DeepCellId& b) const noexcept {
            return a.shell != b.shell ? a.shell < b.shell : a < b;
        }
    };
    using Seeds = std::set<DeepCellId, Lowest>;
    /// What is being followed.
    enum class Phase : std::uint8_t { Firm, Leaves, LeavesAlone };
    struct Search {
        DeepCellId from;
        Phase phase = Phase::Firm;
        std::unordered_set<DeepCellId> seen;  ///< all joined to `from`
        Seeds next;
        /// Of the leaves around what is loose, how many cells away it is, and
        /// how many anything firm that stands: the nearest first.
        std::unordered_map<DeepCellId, int> from_loose, from_standing;
        std::queue<std::pair<DeepCellId, int>> leaves, standing;
    };

    /// Follows one more cell of the search. True if it is over, with what is
    /// loose in `loose`, if anything.
    bool look(std::vector<DeepCellId>& loose);
    bool look_firm();
    bool look_leaves(std::vector<DeepCellId>& loose);
    bool look_leaves_alone(std::vector<DeepCellId>& loose);
    void begin_next();
    [[nodiscard]] std::vector<DeepCellId> beside(const DeepCellId& cell) const;
    /// Of those, the ones it is joined to, and what they hold.
    struct Joined {
        DeepCellId cell;
        std::uint8_t contents = 0;
    };
    [[nodiscard]] std::vector<Joined> joined(const DeepCellId& cell) const;
    /// Lets cells fall, if they have room to. True if so.
    bool let_loose(const std::vector<DeepCellId>& cells, std::vector<DeepCellId>& left);
    /// May a piece be this many cells down?
    [[nodiscard]] bool has_room(const FallingPiece& piece, std::uint32_t cells) const;
    /// Is it in water there, in part, and does it float?
    struct Afloat {
        bool wet = false;
        bool floats = false;
    };
    [[nodiscard]] Afloat afloat(const FallingPiece& piece, std::uint32_t cells) const;
    /// Does it float where it is, not let loose yet, by the water beside it?
    [[nodiscard]] bool lies_afloat(const FallingPiece& piece) const;
    void put_down(const FallingPiece& piece);
    /// Is it a tree that would not stay upright?
    [[nodiscard]] bool topples(const FallingPiece& piece) const;
    void begin_tipping(FallingPiece& piece) const;
    /// Tries one more way for it to go, and takes the best after the last.
    /// False if there is none: it stays upright.
    bool try_way(FallingPiece& piece) const;
    /// Turns it for some seconds. True once it stops.
    bool tip(FallingPiece& piece, double seconds) const;
    /// Would some of it, turned so far, be in what is firm?
    [[nodiscard]] bool meets(const FallingPiece::Tipping& tipping, const Turn& turn, double angle,
                             std::size_t every) const;
    void lay_down(FallingPiece& piece);
    /// Has it a slope, with air or water in what that leaves?
    [[nodiscard]] bool open_rest(const DeepCellId& cell) const;

    /// read_() of a cell, kept while the search goes on: each is asked for
    /// from all around it, and to work one out of the terrain takes long.
    const CellFill& known(const DeepCellId& cell) const;

    const DeepBall& ball_;
    mutable std::unordered_map<DeepCellId, CellFill> known_;
    Read read_;
    Write write_;
    Seeds firm_seeds_, leaf_seeds_;  ///< to be looked at
    std::unordered_set<DeepCellId> held_;  ///< firm, and known to be held
    std::optional<Search> looking_;
    std::vector<FallingPiece> falling_;
    std::optional<Vec3> watcher_;
    std::uint64_t number_ = 0;
};

}  // namespace sphorex::terrain
