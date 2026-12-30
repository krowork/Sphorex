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
// anything firm that stands, up to kLeafReach cells away; and what touches them
// only by an edge or a corner, as some branches do, if it is joined to nothing else. Leaves joined to
// nothing firm fall by themselves.
//
// Falling. A piece speeds up as gravity has it, slower through water, and
// stops where one of its firm cells would go into another, or where it
// floats, by what its cells weigh (Matters). It goes through leaves,
// and those in its way are gone; its own are lost where they end in something
// firm. One of leaves alone stops at anything.
//
// Weight. What an edit leaves held must bear itself too (cell_bear.cpp), by the
// strengths of what it is made of (Matters); the rest is taken to. What has
// nothing under it, a roof, a floor, a branch, hands its weight from cell to
// cell to what stands nearest; where that bends or shears a joint more than it
// bears, the joint breaks, its share goes round by the others if it can, and
// what is left with none falls. And at each level of what stands on the ground
// the weight over it presses and, if it is not over its middle, bends it: where
// that is too much, that level crumbles to nothing and what was on it comes
// down. What falls leaves others to bear more, which are looked at in turn.
//
// Turning over. What stops where its weight is not over what it stands on turns
// over the edge of that, to a side where there is none under it. So does what
// is slender, however well it stands, if it is kLeastHighM high: a tower or a
// wall for which a small push would do (kUnsteady), and any tree, its firm
// cells mostly of wood and taller than wide. Those go away from who watches
// (keep_from()) and to where they lean, if nothing is in the way right beside
// them. What is squat stays as it stopped.
// It turns faster and faster, until a firm cell of it would go into another
// that does not give way. There it is made of the ball's cells anew
// (turned_cells()), each with the shape that fills best what the turned piece
// has in it, and least sticks out of those beside it (what is left of a slope of the ground is filled by it too,
// CellFill::rest); those may be some more or fewer than before, but hold
// together. What its own slopes leave over the ground stays open: the ground does
// not come up into it. Then it is looked at as after any edit, and what lies on nothing
// falls the rest of the way.
//
// Blows. What a piece turning over meets may give way (cell_blow.cpp): the
// firm cells joined to the one it hits are followed down to where they widen
// into the ground, and of the levels between, the one that would break first is
// looked for, by how it is bent there: its section modulus, by its material's
// strength (Matters), over how high the blow comes. If what the piece has
// going sideways is more than it takes to bend that until it breaks, all over
// that level comes loose with its leaves and turns over too, the way it was
// hit; the two go on with what is left, shared by what each weighs. Else the
// piece stops against it. So a tree brings down walls and pillars of stone and
// far thinner trees; the ground, or what is wider than the blow is high, never.
//
// Blasts. An explosion (cell_blast.cpp) digs a crater: from where it is, it
// goes out through what is there, and is spent by how much of it that is and
// how strong (Matters), so that it goes far through sand, less through stone
// and leaves what is behind that. What it leaves standing is pushed out by the
// air (a gust): what it sees is followed to its weakest level as with a blow,
// and turns over if the push on what it shows, by its lever, gives it more than
// that takes to break. What it only leaves without support falls as after any
// edit, away from it. Of the crater itself, what was nearest is gone, and some
// of the rest is thrown (cell_throw.cpp): blocks of a few cells, that fly as
// anything thrown does, turning, go through leaves, fall back off the sides of
// what they hit without harming it, and where they come down are cells of the
// ball again, on top of what is there.
//
// Cracks. What stops hard may break itself (cell_break.cpp), by the same
// strengths. One turning over is bent between the edge it turned over and what
// it met; one that came straight down, where it sticks out past what it stops on
// or spans a gap. Of the places across it, cut along the sides of its cells, the
// one bent most for what holds it there gives way, if enough of the energy goes
// into it: a neck, the level of the windows, a joint of something weaker. Each
// half goes on with the speed left, as a piece of its own, and may break again,
// but into none shorter than thick. So stone comes down in blocks, and a trunk
// whole.
//
// The search is made a part at a time (search()), so that a frame stays short
// with the largest pieces; an edit meanwhile begins it again.
#pragma once

#include "sphorex/cell_shape.hpp"
#include "sphorex/deep_ball.hpp"
#include "sphorex/terrain/cell_bond.hpp"
#include "sphorex/terrain/deep_edits.hpp"
#include "sphorex/terrain/deep_material.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sphorex::terrain {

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
    /// What it is doing. One goes from each to a later one, or stops; one that
    /// turned no farther than it began to, back to Leans.
    enum class Motion : std::uint8_t {
        Falls,  ///< straight down
        Leans,  ///< came down, about to turn over: where to is being looked for
        Turns,  ///< over its edge
        Flies,  ///< thrown by a blast
        Lies,   ///< stopped after it turned or flew, being put in cells
    };
    Motion motion = Motion::Falls;
    std::uint64_t number = 0;  ///< of its own
    std::vector<Part> parts;
    double fallen = 0.0;  ///< cells down from where it was
    double speed = 0.0;   ///< m/s down
    /// How far down it is known to have room, in cells: it stands there if
    /// it has none farther.
    std::uint32_t room = 0;
    /// Turning over, once it has come down as far as it had room:
    /// from there.
    std::optional<Turn> turn;
    /// Thrown by a blast: it turns about its own middle,
    /// `turn`'s pivot, and has flown so far besides.
    struct Flight {
        Vec3 flown;     ///< m
        Vec3 velocity;  ///< m/s
    };
    std::optional<Flight> flight;
    /// Stopped after it turned over or flew, the cells it is in.
    std::vector<Part> landed;

    /// A cell of the ball some cells down.
    [[nodiscard]] static DeepCellId down(DeepCellId cell, std::uint32_t cells) noexcept {
        cell.shell -= cells;
        return cell;
    }

private:
    friend class CellFall;
    std::vector<DeepCellId> soles_;  ///< its cells that would meet others first
    double weight_ = 0.0;            ///< in whole cells of water
    bool light_ = false;  ///< of leaves alone
    std::optional<Vec3> away_;  ///< from the blast that let it loose
    /// How it turns over.
    struct Tipping {
        std::vector<Vec3> firm;  ///< the middles of its firm cells that may meet others
        Vec3 middle;             ///< of its weight
        std::vector<Vec3> feet;  ///< the middles of the cells it stands on, under them
        std::vector<Vec3> corners;  ///< and their corners, out to which it is held
        Vec3 under;              ///< the middle of its feet
        std::optional<Vec3> away;  ///< from there, not from who watches
        double steady = 0.0;     ///< it goes only where it is less than this far from tipping
        double tonnes = 0.0;
        double inertia = 0.0;    ///< about the axis, over its weight (m²)
        double reach = 0.0;      ///< of the farthest of them from the axis (m)
        /// Of its turning (t·m²), and its energy at so many radians a second (kJ).
        [[nodiscard]] double moment() const noexcept { return tonnes * inertia; }
        [[nodiscard]] double energy(double speed) const noexcept { return 0.5 * moment() * speed * speed; }
        /// Until it is known where to: each way it may go, and the best so far.
        std::size_t tried = 0;
        double best = 0.0;
        std::optional<Turn> way;
        std::size_t chosen = 0;
        std::set<std::size_t> barred;  ///< those in which it was stopped at once
        /// Stopped, the cells it will be in, and how many of them were looked at.
        std::optional<std::vector<Part>> lies;
        std::size_t looked = 0;
    };
    std::optional<Tipping> tipping_;
};

/// The cells of the ball that a piece fills turned by so much from where it
/// came down to (FallingPiece::room), each with the shape that fits best, and
/// its leaves in what that leaves.
[[nodiscard]] std::vector<FallingPiece::Part> turned_cells(const DeepBall& ball, const FallingPiece& piece,
                                                           const Turn& turn);
/// The cells that a piece thrown is in by now, a whole one for each of its
/// parts, as it will lie (FallingPiece::flight): the one its middle is in or, if
/// another part has it, the next free over that.
[[nodiscard]] std::vector<FallingPiece::Part> flown_cells(const DeepBall& ball, const FallingPiece& piece);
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
    CellFall(const DeepBall& ball, Read read, Write write, const Matters& matters = deep_material_matters());

    /// Cells were edited: what those now open held up may be loose, and those
    /// now with a slope and what they touched before.
    void edited(std::span<const DeepCellId> cells);
    /// The cells that an explosion takes away, of so many kilograms of TNT (up
    /// to kMostKg) at a place: nothing is changed.
    [[nodiscard]] std::vector<DeepCellId> crater(const Vec3& place, double tnt_kg) const;
    /// What some cells hold, as parts of a piece.
    [[nodiscard]] std::vector<FallingPiece::Part> held_in(std::span<const DeepCellId> cells) const;
    /// It went off and its crater, written already, is of air; it held this
    /// (held_in(), before). Some of that is thrown, what is around is
    /// pushed, and what lost its support falls, as search() and step() go on.
    void exploded(const Vec3& place, double tnt_kg, std::span<const FallingPiece::Part> crater);
    /// Both, writing the crater. Returns its cells.
    std::vector<DeepCellId> explode(const Vec3& place, double tnt_kg);
    /// Looks for what is loose, through `most` cells at most, and lets it
    /// fall; and for what those falling hit, that gives way. Returns the cells it left (now of air).
    std::vector<DeepCellId> search(std::size_t most);
    /// Is there nothing to look at?
    [[nodiscard]] bool searched() const noexcept;

    /// Trees fall away from here, if they may: from who is looking.
    void keep_from(const std::optional<Vec3>& place) { watcher_ = place; }

    /// Has the pieces fall for some seconds. Returns those that stopped, each
    /// `fallen` a whole number of cells, or `landed`, whose cells are written.
    std::vector<FallingPiece> step(double seconds);
    [[nodiscard]] const std::vector<FallingPiece>& falling() const noexcept { return falling_; }
    /// How many of those a blast threw. They hold back none of the others.
    [[nodiscard]] std::size_t flying() const noexcept;
    /// Has only those fly on, as step() does too, without writing anything: for
    /// who is still writing what the last step gave.
    void fly(double seconds);
    /// Nothing falls or flies, nor may be about to.
    [[nodiscard]] bool still() const noexcept { return searched() && falling_.empty(); }
    /// Has all that is loose, or may be, fall and stop at once.
    void settle();

    static constexpr double kMostKg = 1000.0;     ///< of TNT, a blast
    static constexpr std::size_t kMostThrown = 28;  ///< pieces, by a blast
    static constexpr std::size_t kMostFlying = 84;  ///< by all of them
    static constexpr double kGravity = 9.81;      ///< m/s²
    static constexpr double kMostSpeed = 40.0;    ///< m/s, through the air
    static constexpr double kWaterSpeed = 3.0;    ///< m/s
    static constexpr std::uint32_t kDeep = 64;
    static constexpr std::size_t kMostCells = 8192;
    static constexpr int kLeafReach = 12;
    static constexpr std::size_t kMostStray = 128;  ///< cells joined to each other, touched by a corner
    /// Lower than this, what stands stays upright (m), and so does what is
    /// farther from tipping than this: how far from over its edge its weight
    /// is, over how high it is. What is some twice higher than wide is
    /// nearer.
    static constexpr double kLeastHighM = 4.0;
    static constexpr double kUnsteady = 0.5;
    static constexpr double kMostTurn = 2.0;  ///< radians: down a slope
    /// With this many falling, blows let loose no more, and none breaks.
    static constexpr std::size_t kMostFalling = 12;
    /// What has more cells than this in a level is held there, and what has
    /// more than those in all.
    static constexpr std::size_t kWidest = 256;
    static constexpr std::size_t kMostStruck = 3072;
    /// What goes this many cells down stands, for what hangs beside it; and
    /// what is as thick bears itself.
    static constexpr std::uint32_t kFooted = 24;
    /// Of what hangs, so many columns are weighed at once, the nearest.
    static constexpr std::size_t kMostRuns = 1024;

private:
    /// The lowest first, and those alike in an order of their own.
    struct Lowest {
        bool operator()(const DeepCellId& a, const DeepCellId& b) const noexcept {
            return a.shell != b.shell ? a.shell < b.shell : a < b;
        }
    };
    using Seeds = std::set<DeepCellId, Lowest>;
    /// What is being followed.
    enum class Phase : std::uint8_t { Firm, Strays, Leaves, LeavesAlone };
    struct Search {
        DeepCellId from;
        Phase phase = Phase::Firm;
        std::unordered_set<DeepCellId> seen;  ///< all joined to `from`
        Seeds next;
        /// Those loose around which strays are looked for, and what stands there.
        std::vector<DeepCellId> around;
        std::unordered_set<DeepCellId> stand;
        /// Of the leaves around what is loose, how many cells away it is, and
        /// how many anything firm that stands: the nearest first.
        std::unordered_map<DeepCellId, int> from_loose, from_standing;
        std::queue<std::pair<DeepCellId, int>> leaves, standing;
        bool collapses = false;  ///< it was held, but too heavy: others may be now
    };

    /// What has nothing under it, joined to a cell: in runs, those of a column
    /// one over the other.
    struct Hanging {
        struct Run {
            std::vector<DeepCellId> cells;  ///< from the lowest
            double tonnes = 0.0;
            Vec3 place;         ///< all at one height
            double side = 0.0;  ///< of its triangle (m)
            bool followed = false;
        };
        struct Joint {
            std::int32_t a = 0, b = 0;  ///< the runs (b: -1, something that stands)
            int tall = 0;               ///< cells
            double strength = 0.0;      ///< MPa, their sum
            Vec3 there;                 ///< where b is
        };
        DeepCellId from;
        std::vector<Run> runs;
        std::vector<Joint> joints;
        std::unordered_map<DeepCellId, std::int32_t> run;  ///< of a cell
        std::set<std::pair<double, std::int32_t>> next;    ///< the nearest first
    };
    /// What stands on the ground and a cell is of, down to it.
    struct Standing {
        struct Highest {
            bool operator()(const DeepCellId& a, const DeepCellId& b) const noexcept {
                return a.shell != b.shell ? a.shell > b.shell : a < b;
            }
        };
        DeepCellId from;
        std::vector<DeepCellId> cells;
        std::vector<char> ground;  ///< is each of them? What it is joined to is not followed
        std::vector<std::vector<std::uint32_t>> joined;
        std::unordered_map<DeepCellId, std::uint32_t> index;
        std::set<DeepCellId, Highest> next;
    };

    /// Where a piece turning over meets something firm.
    struct Contact {
        DeepCellId cell;
        Vec3 place;
    };
    /// What a piece hits, or is about to: worked out a part at a time by
    /// search(), as what is loose.
    struct Blow {
        enum class Stage : std::uint8_t {
            Follows,  ///< what is joined to it
            Leaves,   ///< and strays, that go with what would break off
            Known,    ///< whether it may break, and with how much
            Goes,     ///< it does
        };
        struct Highest {
            bool operator()(const DeepCellId& a, const DeepCellId& b) const noexcept {
                return a.shell != b.shell ? a.shell > b.shell : a < b;
            }
        };
        Contact at;
        Vec3 ahead;  ///< the way it is hit, level
        Stage stage = Stage::Follows;
        /// The firm cells joined to it, and to which of them each is joined.
        std::vector<DeepCellId> cells;
        std::vector<std::vector<std::uint32_t>> joined;
        std::unordered_map<DeepCellId, std::uint32_t> index;
        std::set<DeepCellId, Highest> next;
        std::unordered_map<std::uint32_t, std::size_t> in_shell;
        /// What would break off, if anything, and what that takes (kJ).
        std::optional<FallingPiece> piece;
        double takes = 0.0;
        double high = 0.0;  ///< how far over where it breaks it is hit (m)
        Turn way;
        std::vector<DeepCellId> soles;
        Search search;  ///< of those
    };

    /// The push of a blast on what stands around, worked out a part at a time.
    struct Gust {
        Vec3 place;
        double kg = 0.0;
        double reach = 0.0;      ///< m
        std::size_t ray = 0;     ///< the one being followed, to what it meets
        double along = 0.0;      ///< how far (m)
        std::vector<std::pair<double, DeepCellId>> met;  ///< how far, the nearest last once all are
        bool sorted = false;
        std::unordered_set<DeepCellId> seen;  ///< of what was looked at already
        std::optional<Blow> blow;             ///< on the last of those met
    };
    struct Blast {
        Vec3 place;
        double reach = 0.0;
    };

    /// Follows one more cell of the search. True if it is over, with what is
    /// loose in `loose`, if anything.
    bool look(std::vector<DeepCellId>& loose);
    bool look_firm();
    /// All in `seen` is loose: what goes with it.
    static void look_for_strays(Search& search);
    void look_strays(Search& search) const;
    /// The strays and then the leaves. True if it is over.
    bool look_with(Search& search, std::vector<DeepCellId>& loose) const;
    bool look_leaves(Search& search, std::vector<DeepCellId>& loose) const;
    /// All that goes: other leaves may have hung from those.
    void all_go(const Search& search, const std::vector<DeepCellId>& loose);
    bool look_leaves_alone(std::vector<DeepCellId>& loose);
    void begin_next();
    [[nodiscard]] std::vector<DeepCellId> beside(const DeepCellId& cell) const;
    /// It and those of its level that share a corner with it.
    [[nodiscard]] std::vector<DeepCellId> around(const DeepCellId& cell) const;
    /// Of those beside it, the ones it is joined to, and what they hold.
    struct Joined {
        DeepCellId cell;
        std::uint8_t contents = 0;
    };
    [[nodiscard]] std::vector<Joined> joined(const DeepCellId& cell) const;
    [[nodiscard]] FallingPiece gather(const std::vector<DeepCellId>& cells) const;
    /// Works out its soles_, by its parts, and what it weighs.
    void find_soles(FallingPiece& piece) const;
    /// Its cells are of air now.
    void take_out(FallingPiece& piece, std::vector<DeepCellId>& left);
    void write(std::span<const CellEdit> edits);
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
    /// The way n of so many, all around: the first, away from who watches.
    [[nodiscard]] Vec3 way_ahead(const FallingPiece::Tipping& tipping, std::size_t n, std::size_t of) const;
    /// Would it not stay as it is, now that begin_tipping() has worked out how
    /// it stands? How far it may be from tipping the ways it goes.
    bool topples(FallingPiece& piece) const;
    void begin_tipping(FallingPiece& piece) const;
    /// Tries one more way for it to go, and takes the best after the last.
    /// False if there is none: it stays upright.
    bool try_way(FallingPiece& piece) const;
    /// Stopped as soon as it began, it tries the other ways. False if it did not
    /// just begin, or there are none.
    bool turn_back(FallingPiece& piece);
    void set_way(FallingPiece& piece, const Turn& way) const;
    /// Do as many fall as may, with so many more, not counting those that fly?
    [[nodiscard]] bool crowded(std::size_t more = 0) const noexcept;
    // A piece for some seconds more, by its motion. True once it is in cells again.
    bool move(FallingPiece& piece, double seconds);
    bool fall_down(FallingPiece& piece, double seconds);
    bool lean(FallingPiece& piece, double seconds);
    /// Turns it for some seconds. True once it stops.
    bool tip(FallingPiece& piece, double seconds);
    /// The cell that has something firm at a place, if any: over a slope there
    /// is room.
    [[nodiscard]] std::optional<DeepCellId> firm_at(const Vec3& place) const;
    /// Has a cell something firm at a place in it, by what `read` tells of each?
    template <typename Look>
    [[nodiscard]] bool firm_in(const DeepCellId& cell, const Vec3& place, const Look& read) const;
    /// What some of it, turned so far, would come into that is firm.
    [[nodiscard]] std::optional<Contact> meets(const FallingPiece::Tipping& tipping, const Turn& turn, double angle,
                                               std::size_t every) const;
    /// How much of a piece's way at a place goes sideways: how high the place
    /// is over the axis (m), and the share of its energy.
    struct Sideways {
        double high = 0.0;
        double share = 0.0;
        Vec3 ahead;
    };
    [[nodiscard]] static Sideways sideways(const Turn& turn, const Vec3& place);
    /// Begins to work out what it hits there.
    void look_at_blow(const FallingPiece& piece, const Contact& contact);
    /// Does what it hits stand? None if it is not known yet, or it is going.
    std::optional<bool> stands(const FallingPiece& piece, const Contact& contact);
    void follow_blow(Blow& blow) const;
    void find_weakest(Blow& blow) const;
    /// A cell may bear more than it did, or what is joined to it less.
    void bear(const DeepCellId& cell);
    /// What was being weighed is not as it was: from its beginning.
    void bear_again();
    /// Weighs one more cell of what is to be. False if nothing is.
    bool look_bearing(std::vector<DeepCellId>& left);
    /// The run a firm cell is of (-1: it stands).
    std::int32_t run_of(Hanging& hanging, const DeepCellId& cell) const;
    void follow_hanging(Hanging& hanging);
    void weigh_hanging(Hanging& hanging);
    /// Is it of the ground: of a level that is wide, and firm far down?
    /// None if it is not known yet: level_ is to be followed.
    std::optional<bool> grounded(const DeepCellId& cell);
    void follow_level();
    /// Does nothing go on under it?
    [[nodiscard]] bool is_last(const DeepCellId& cell) const;
    void follow_standing(Standing& standing, std::vector<DeepCellId>& left);
    void weigh_standing(Standing& standing, std::vector<DeepCellId>& left);
    /// Those beside cells that are no more are to be looked at.
    void look_beside(const std::vector<DeepCellId>& gone);
    /// Goes on with those being worked out. True if there was any.
    bool look_blows(std::vector<DeepCellId>& left);
    /// Goes on until it is known what would break off, and what that takes.
    void follow(Blow& blow) const;
    /// What a blow breaks off goes, as fast as its turn is.
    void break_off(Blow blow, std::vector<DeepCellId>& left);
    /// Throws some of what a crater held.
    void throw_out(const Vec3& place, double kg, std::span<const FallingPiece::Part> crater);
    /// firm_at() and whether there is water, asked for each time: what was read
    /// is kept only while nothing is being written, and what flies goes on
    /// meanwhile.
    [[nodiscard]] bool firm_now(const Vec3& place) const;
    [[nodiscard]] bool wet_now(const Vec3& place) const;
    /// Has those that came down be cells again.
    void land_thrown(std::vector<FallingPiece>& stopped);
    /// Goes on with the first gust. False if there is none.
    bool look_gusts(std::vector<DeepCellId>& left);
    void follow_ray(Gust& gust) const;
    /// Begins with the next of what it met. False if there is no more.
    bool push_next(Gust& gust) const;
    /// How fast a gust has what would break off turn (radians a second), if it
    /// is enough to break it.
    [[nodiscard]] std::optional<double> pushed(const Gust& gust, const Blow& blow) const;
    void strike(std::uint64_t by, Blow blow, std::vector<DeepCellId>& left);
    /// Does it break as it stops, against what it met turning over or, if
    /// none, straight down? Then it is the half nearer the edge, or the middle, and
    /// the other is in broken_.
    bool breaks(FallingPiece& piece, const Contact* contact);
    /// Some of its cells, going on with this share of its speed.
    FallingPiece part_of(const FallingPiece& whole, std::vector<FallingPiece::Part> parts, double share);
    /// Has it lie where it stopped, some cells a step for a frame to stay
    /// short. True once it does.
    bool lay_down(FallingPiece& piece);
    /// The cell that fills what a shape leaves of one, over it or under it, if
    /// any does.
    [[nodiscard]] std::optional<DeepCellId> beside_rest(const DeepCellId& cell, CellShape shape) const;
    /// Has what the slopes of a piece that lies down leave stay open, where
    /// what was there already, as the ground under it, would fill it.
    void keep_rests_open(std::vector<CellEdit>& edits) const;
    /// Has it a slope, with air or water in what that leaves?
    [[nodiscard]] bool open_rest(const DeepCellId& cell) const;
    template <typename Look>
    [[nodiscard]] bool open_rest(const DeepCellId& cell, const Look& read) const;
    /// Has what stopped be cells of the ball again, all that does at once: what is
    /// firm goes where nothing firm is, or in what a slope leaves if it fills
    /// that; leaves, where there is nothing or, if they are `over_leaves`, but
    /// leaves. Returns those there are, as they are.
    std::vector<FallingPiece::Part> lie(std::span<const FallingPiece::Part> parts, bool over_leaves);

    /// Of a whole cell of water, how much weighs what is in a cell, and how
    /// much water it takes the place of.
    [[nodiscard]] double weight_of(const CellFill& fill) const;
    [[nodiscard]] double share_of(const CellFill& fill) const;
    /// What a cell weighs with that in it (t).
    [[nodiscard]] double tonnes_of(const DeepCellId& cell, const CellFill& fill) const;

    /// read_() of a cell, kept while the search goes on: each is asked for
    /// from all around it, and to work one out of the terrain takes long.
    const CellFill& known(const DeepCellId& cell) const;

    const DeepBall& ball_;
    mutable std::unordered_map<DeepCellId, CellFill> known_;
    /// Which cells are firm, kept from one step to the next too: the water that
    /// runs meanwhile changes none.
    mutable std::unordered_map<DeepCellId, bool> firm_;
    Read read_;
    Write write_;
    Matters matters_;
    Seeds firm_seeds_, leaf_seeds_;  ///< to be looked at
    std::unordered_set<DeepCellId> held_;  ///< firm, and known to be held
    std::optional<Search> looking_;
    Seeds hang_seeds_, stand_seeds_;  ///< to be weighed
    std::unordered_map<DeepCellId, bool> ground_;  ///< those looked at (grounded())
    /// The cells of a level joined to each other, being looked at.
    struct Level {
        std::vector<DeepCellId> cells;
        std::unordered_set<DeepCellId> in;
        std::size_t looked = 0;
        std::size_t sampled = 0, deep = 0;  ///< of some of them, those firm far down
    };
    std::optional<Level> level_;
    std::optional<Hanging> hanging_;
    std::optional<Standing> standing_;
    std::map<std::uint64_t, Blow> blows_;  ///< by the number of the piece that gives it
    std::vector<FallingPiece> falling_;
    std::vector<FallingPiece> broken_;  ///< off those of falling_, to be with them after the step
    std::vector<Gust> gusts_;     ///< the first is being worked out
    std::optional<Blast> blast_;  ///< the last, until all is still
    std::optional<Vec3> watcher_;
    std::uint64_t number_ = 0;
};

}  // namespace sphorex::terrain
