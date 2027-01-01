// Sphorex terrain — the cells that fall once an edit leaves them with nothing
// to hold them up: one, a wall, a whole tree.
//
// They fall straight down, each along its own column, so that
// they are cells of the ball again wherever they stop, as they were: their
// contents. While they fall they are a FallingPiece, in no
// cell; who draws it puts it where it is by now (FallingPiece::fallen).
//
// What holds what. Cells hold each other up where they are joined
// (cell_bond.hpp): through the sides in which they touch, and over and under.
// Those of leaves (is_foliage()) are light: they hold up no more than other
// leaves, as the crowns of a wood touch and a tree cut down would else hang
// from the next. The others are firm. After an edit, the firm
// cells beside what it opened are followed, the lowest first, through the firm
// ones they are joined to: if the way gets kDeep cells under where it began, to
// a sea's ice or to more than most_cells(), they are held; if it ends before,
// all of them are loose. With them go the leaves nearer to them than to
// anything firm that stands, up to leaf_reach() cells away; and what touches them
// only by an edge or a corner, as some branches and leaves do, if it is joined
// to nothing else. A few firm cells that touch nothing but leaves, as some twigs,
// hold none: they go with them. Leaves joined to nothing firm fall by themselves; what they are joined to is followed too, as
// it may be a trunk cut under them, that stood on those leaves alone.
// Snow that lies on leaves alone holds none: it goes with them, and is shaken
// off as they fall (its cells are of leaves from then on).
//
// Fine cells. Those limits are of cells of 0.9 m, and a tree of cells of 8 cm is
// of a million. Finer than some 25 cm, all this is first told by blocks of 30 to
// 60 cm (cell_rough.cpp): what has less than half of a block firm holds no
// more than leaves do. What is loose so, but for a few cells, is weighed on
// those: if they do not bear it they crumble, and it falls. Only then
// is it told by the cells themselves, of what is too small for the blocks.
// A piece of very many of them falls, turns over, hits and breaks as its blocks
// (cell_body.cpp), and its cells are only drawn, until it lies.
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
// (turned_cells()), those that the turned piece fills best and that least
// stick out of the others; those may be some more or fewer than before, but
// hold together. Then it is looked at as after any edit, and what lies on
// nothing falls the rest of the way.
//
// Blows. What a piece turning over or thrown meets may give way
// (cell_blow.cpp): the firm cells joined to the one it hits are followed down
// to where they widen into the ground, and of the levels between, the one that would break first is
// looked for, by how it is bent there: its section modulus, by its material's
// strength (Matters), over how high the blow comes. If what the piece has
// going sideways is more than it takes to bend that until it breaks, all over
// that level comes loose with its leaves and turns over too, the way it was
// hit; the two go on with what is left, shared by what each weighs. Else the
// piece stops against it. So a tree brings down walls and pillars of stone and
// far thinner trees; the ground, or what is wider than the blow is high, never.
// What comes straight down, or flies down, gives its blow to what it lands on.
// If none of that has something firm down to kFooted cells under it, as a wall
// has and a roof or a floor has not, what is under the piece is sheared from
// what is around it, by the same strengths: if it has more energy than that
// takes, it knocks it out, and both fall on to what is under that, and may
// go through it too. What is left around the hole is weighed again.
// The top of a wall no thicker than some 2 m may give as well: what comes
// straight down crushes it to nothing, by what is right over it and what its
// material bears pressed, a cell at a time; never its foot.
// What turns over does so too, if what it hits stands from the side, and goes
// on turning: a tree sinks a roof. So that it gets to it, what it meets of the
// top of such a wall is sheared off instead, a cell at a time, and flies on a
// little.
//
// Blasts. An explosion (cell_blast.cpp) digs a crater: from where it is, it
// goes out through what is there, and is spent by how much of it that is and
// how strong (Matters), so that it goes far through sand, less through stone
// and leaves what is behind that. What it leaves standing is pushed out by the
// air (a gust): what it sees is followed to its weakest level as with a blow,
// and turns over if the push on what it shows, by its lever, gives it more than
// that takes to break. What it only leaves without support falls as after any
// edit, away from it. The roofs over it and the floors under it are pushed first,
// by the gust and, in a room, by the gas shut in there: that presses on all of
// it by the charge over how much room there is, less if half open or so, none
// from there on. If that is more than what they weigh and it takes to shear them
// from what is around (as Blows), a roof goes up in blocks and a floor down. Of the crater itself, what was nearest is gone, and some
// of the rest is thrown (cell_fly.cpp): blocks of a few cells, that fly as
// anything thrown does, turning, go through leaves, bring down what they hit
// from the side as any blow does or fall back off it, and where they come down
// are cells of the ball again, on top of what is there.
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
// Each is a part of its own (src/sphorex/terrain, cell_*.hpp): the cells as
// they all read them, what is loose, what bears, the pieces and the blasts.
// CellFall has them go on in turn (cell_fall.cpp).
//
// The search is made a part at a time (search()), so that a frame stays short
// with the largest pieces; an edit meanwhile begins it again.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/terrain/deep_edits.hpp"
#include "sphorex/terrain/deep_material.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace sphorex::terrain {

namespace fall {
class Engine;
struct Body;
class Pieces;
class Blasts;
}  // namespace fall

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
    friend class fall::Pieces;
    friend class fall::Blasts;
    std::vector<DeepCellId> soles_;  ///< its cells that would meet others first
    double weight_ = 0.0;            ///< in whole cells of water
    bool light_ = false;  ///< of leaves alone
    std::optional<Vec3> away_;  ///< from the blast that let it loose
    std::shared_ptr<const fall::Body> body_;  ///< by blocks, if it is of very many fine cells
    /// How it turns over.
    struct Tipping {
        std::vector<Vec3> firm;  ///< the middles of its firm cells that may meet others
        std::vector<Vec3> probes;  ///< of those, one here and there if they are fine: what tells that it meets any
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
        std::shared_future<std::vector<Part>> making;  ///< those, on another thread, if they are many
        std::size_t looked = 0;
    };
    std::optional<Tipping> tipping_;
};

/// The cells of the ball that a piece fills turned by so much from where it
/// came down to (FallingPiece::room): those it fills most of.
[[nodiscard]] std::vector<FallingPiece::Part> turned_cells(const DeepBall& ball, const FallingPiece& piece,
                                                           const Turn& turn);
/// The cells that a piece thrown is in by now, a whole one for each of its
/// parts, as it will lie (FallingPiece::flight): the one its middle is in or, if
/// another part has it, the next free over that.
[[nodiscard]] std::vector<FallingPiece::Part> flown_cells(const DeepBall& ball, const FallingPiece& piece);

/// The cells that an edit may have let loose, and those falling, over cells
/// that it reads and writes through functions. For one thread.
class CellFall {
public:
    /// What a cell of the ball holds.
    using Read = std::function<std::uint8_t(const DeepCellId&)>;
    using Write = std::function<void(std::span<const CellEdit>)>;

    /// The ball must outlive it.
    CellFall(const DeepBall& ball, Read read, Write write, const Matters& matters = deep_material_matters());
    ~CellFall();

    /// Cells were edited: what those now open held up may be loose.
    /// All that was given to write is to be where Read finds it by now.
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
    void keep_from(const std::optional<Vec3>& place);

    /// Has the pieces fall for some seconds. Returns those that stopped, each
    /// `fallen` a whole number of cells, or `landed`, whose cells are written.
    /// Who writes may take a while to: until it is all where Read finds it, the
    /// cells are not `written`, and count as if they were. Those of these
    /// numbers stay where they are meanwhile.
    std::vector<FallingPiece> step(double seconds, bool written = true, std::span<const std::uint64_t> waiting = {});
    [[nodiscard]] const std::vector<FallingPiece>& falling() const noexcept;
    /// How many of those a blast threw. They hold back none of the others.
    [[nodiscard]] std::size_t flying() const noexcept;
    /// Nothing falls or flies, nor may be about to.
    [[nodiscard]] bool still() const noexcept { return searched() && falling().empty(); }
    /// Has all that is loose, or may be, fall and stop at once.
    void settle();

    static constexpr double kMostKg = 1000.0;     ///< of TNT, a blast
    static constexpr std::size_t kMostThrown = 28;  ///< pieces, by a blast
    static constexpr std::size_t kMostFlying = 84;  ///< by all of them
    static constexpr double kGravity = 9.81;      ///< m/s²
    static constexpr double kMostSpeed = 40.0;    ///< m/s, through the air
    static constexpr double kWaterSpeed = 3.0;    ///< m/s
    static constexpr std::uint32_t kDeep = 64;
    static constexpr std::size_t kMostCells = 8192;  ///< in cells of kCellM, or larger
    static constexpr int kLeafReach = 12;            ///< as those
    /// The two are of so much of a tree: finer cells (deep.depth) make the same
    /// one of many more, up to kMostFine.
    static constexpr double kCellM = 0.9;
    static constexpr std::size_t kMostFine = std::size_t{1} << 21;
    /// Leaves that go with what is loose: this many times as many, as a crown is
    /// of far more cells than its wood.
    static constexpr std::size_t kLeavesToFirm = 4;
    [[nodiscard]] static std::size_t most_cells(const DeepBall& ball) noexcept;
    [[nodiscard]] static int leaf_reach(const DeepBall& ball) noexcept;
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
    std::unique_ptr<fall::Engine> engine_;
};

}  // namespace sphorex::terrain
