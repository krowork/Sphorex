// The pieces that fall, turn over and fly, what they hit and how they break:
// "Falling", "Turning over", "Blows" and "Cracks" of cell_fall.hpp. By their
// motion (FallingPiece::Motion), in cell_pieces.cpp how they fall and are cells
// again, in cell_tip.cpp how they turn over, in cell_fly.cpp how they fly; in
// cell_blow.cpp what they hit, and in cell_break.cpp how they break.
#pragma once

#include "cell_bear.hpp"
#include "cell_body.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sphorex::terrain::fall {

class Pieces {
public:
    /// `begin_again`: cells are about to be written, and what is being worked
    /// out is not so any more.
    /// `came_to_lie`: a piece with a body_ is in these cells by now.
    Pieces(Cells& cells, Loose& loose, Bearing& bearing, std::function<void()> begin_again,
           std::function<void(std::span<const FallingPiece::Part>)> came_to_lie)
        : cells_(cells), loose_(loose), bearing_(bearing), begin_again_(std::move(begin_again)),
          came_to_lie_(std::move(came_to_lie)), ball_(cells.ball()),
          matters_(cells.matters()) {}

    /// Where a piece meets something firm.
    struct Contact {
        DeepCellId cell;
        Vec3 place;
    };
    /// What a piece gives what it meets: what goes sideways, if it turns over or
    /// flies, or down, on all it comes down on.
    struct Hit {
        Contact at;
        Vec3 ahead;           ///< which way (unit)
        double high = 0.0;    ///< turning over, how far the place is from the axis across that way (m)
        double speed = 0.0;   ///< there, that way (m/s)
        double tonnes = 0.0;  ///< what it weighs there, for that speed
        double energy = 0.0;  ///< kJ
        std::vector<DeepCellId> under;  ///< coming down, on these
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
        /// To be followed from there.
        Blow(const Contact& hit, const Vec3& level_ahead)
            : at(hit), ahead(level_ahead), cells{hit.cell}, joined(1), next{hit.cell} {
            index.set(hit.cell, 0);
        }

        Contact at;
        Vec3 ahead;  ///< the way it is hit, level
        /// Or from over it: `cells` are those it came down on, and what goes, if
        /// it does, what is under them.
        bool down = false;
        std::vector<DeepCellId> rims;  ///< of what goes, the tops of walls
        /// Which way those are knocked off, by what turns over. What comes
        /// straight down crushes them: none.
        Vec3 level;
        [[nodiscard]] bool across() const { return level.length_squared() > 0.0; }
        Stage stage = Stage::Follows;
        /// The firm cells joined to it, and to which of them each is joined.
        std::vector<DeepCellId> cells;
        std::vector<std::vector<std::uint32_t>> joined;
        CellMap<std::uint32_t> index;
        std::set<DeepCellId, Highest> next;
        std::unordered_map<std::uint32_t, std::size_t> in_shell;
        /// What would break off, if anything, and what that takes (kJ).
        std::optional<FallingPiece> piece;
        double takes = 0.0;
        Hit given;  ///< once it goes, by what
        double high = 0.0;  ///< how far over where it breaks it is hit (m)
        Turn way;
        std::vector<DeepCellId> soles;
        Search search;  ///< of those
        /// Was it looked at for this? What shares a corner with one that was, may
        /// have been too.
        [[nodiscard]] bool looked_at(const DeepCellId& cell) const {
            if (!down) return index.contains(cell) || search.looked_at(cell);
            return std::ranges::find(cells, cell) != cells.end() ||
                   (piece && std::ranges::binary_search(piece->parts, cell, {}, &FallingPiece::Part::cell));
        }
    };

    [[nodiscard]] const std::vector<FallingPiece>& falling() const noexcept { return falling_; }
    [[nodiscard]] std::size_t flying() const noexcept;
    /// Is any being put in cells after it turned over?
    [[nodiscard]] bool lying() const noexcept;
    /// Do as many fall as may, with so many more, not counting those that fly?
    [[nodiscard]] bool crowded(std::size_t more = 0) const noexcept;
    /// CellFall::step(), and fly().
    std::vector<FallingPiece> step(double seconds, std::span<const std::uint64_t> waiting = {});
    void fly(double seconds);
    /// Lets cells fall, if they have room to. True if so.
    bool let_loose(const std::vector<DeepCellId>& cells, std::vector<DeepCellId>& left);
    /// The same by what they hold. Of very many, it is made ready on another
    /// thread, and is known once let_loosened() says so.
    void loosen(std::vector<FallingPiece::Part> parts);
    [[nodiscard]] bool loosening() const noexcept { return loosening_.has_value(); }
    /// None if it is not ready yet.
    std::optional<bool> let_loosened(std::vector<DeepCellId>& left);
    /// Not to be let loose: what holds them may be another.
    void keep_loosening();
    /// These are not as they were.
    void written(std::span<const CellEdit> edits);
    /// These fly from where they are, turning about their middle.
    void let_fly(std::vector<FallingPiece::Part> parts, const Vec3& velocity, const Vec3& axis, double spin);
    [[nodiscard]] Vec3 middle_of_all(std::span<const FallingPiece::Part> parts) const;
    std::uint64_t next_number() noexcept { return ++number_; }

    /// Trees fall away from here.
    void keep_from(const std::optional<Vec3>& place) { watcher_ = place; }
    /// And what falls within so much of a blast, from that, until calm().
    void blast_from(const Vec3& place, double reach) { blast_ = Blast{place, reach}; }
    void calm() { blast_.reset(); }

    /// Goes on with the blows being worked out. True if there was any.
    bool look_blows(std::vector<DeepCellId>& left);
    [[nodiscard]] bool blows_known() const noexcept;
    void forget_blows() { blows_.clear(); }
    /// Those that these, written just now, may have to do with: what they looked
    /// at is not as it was, or something beside it is gone. What comes to lie is
    /// written over many steps, and none would ever be known meanwhile.
    void forget_blows(std::span<const CellEdit> edits);
    /// Goes on until it is known what would break off, and what that takes.
    void follow(Blow& blow) const;
    /// A blow on these from over or under them, on a roof or a floor: what is
    /// sheared out is all that is under them.
    [[nodiscard]] static Blow blow_through(std::vector<DeepCellId> tops, const Vec3& place);
    /// What a blow breaks off is there no more, and what it held is looked at.
    void take_off(Blow& blow, std::vector<DeepCellId>& left);
    /// These fall straight down, as fast as this to begin with.
    void let_drop(std::vector<FallingPiece::Part> parts, double speed);
    [[nodiscard]] double tonnes_of(const FallingPiece& piece) const;
    /// What a blow breaks off goes, as fast as its turn is.
    void break_off(Blow blow, std::vector<DeepCellId>& left);

private:
    struct Blast {
        Vec3 place;
        double reach = 0.0;
    };

    [[nodiscard]] FallingPiece gather(const std::vector<DeepCellId>& cells) const;
    /// Touches nothing of cells_ that changes: for any thread.
    [[nodiscard]] FallingPiece made_of(std::vector<FallingPiece::Part> parts) const;
    [[nodiscard]] bool may_fall(FallingPiece& piece) const;
    /// Works out its soles_, by its parts, and what it weighs.
    /// The snow on its leaves is shaken off them: they are whole without it.
    void shake_off(FallingPiece& piece) const;
    void find_soles(FallingPiece& piece) const;
    /// Of very many: the lowest in each block, and its body_.
    void find_body(FallingPiece& piece) const;
    /// Its cells are of air now.
    void take_out(FallingPiece& piece, std::vector<DeepCellId>& left);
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

    // A piece for some seconds more, by its motion. True once it is in cells again.
    bool move(FallingPiece& piece, double seconds);
    bool fall_down(FallingPiece& piece, double seconds);
    bool lean(FallingPiece& piece, double seconds);
    /// Turns it for some seconds. True once it stops.
    bool tip(FallingPiece& piece, double seconds);
    void put_down(const FallingPiece& piece);
    /// Has it lie where it stopped, some cells a step for a frame to stay
    /// short. True once it does.
    bool lay_down(FallingPiece& piece);
    /// Has those that flew and came down be cells again.
    void land_thrown(std::vector<FallingPiece>& stopped);

    // Turning over.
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

    // What it hits.
    /// Gives `take` each place where some of it, turned so far, would come into
    /// something firm, until it wants no more.
    template <typename Take>
    void each_met(const FallingPiece::Tipping& tipping, const std::vector<Vec3>& cells, const Turn& turn, double angle, std::size_t every,
                  const Take& take) const;
    /// The first of those.
    [[nodiscard]] std::optional<Contact> meets(const FallingPiece::Tipping& tipping, const Turn& turn, double angle,
                                               std::size_t every) const;
    /// All that it would come into so, as meets().
    [[nodiscard]] std::vector<DeepCellId> under(const FallingPiece::Tipping& tipping, const Turn& turn, double angle) const;
    /// Does what it meets stand, hit from the side and then from over it?
    std::optional<bool> stops(const FallingPiece& piece, const Contact& contact, double angle);
    /// By what it has going a way (unit). If it goes back from there, none.
    [[nodiscard]] Hit hit_that_way(const FallingPiece& piece, const Contact& at, const Vec3& ahead) const;
    [[nodiscard]] Hit hit_beside(const FallingPiece& piece, const Contact& at) const;
    [[nodiscard]] Hit hit_under(const FallingPiece& piece, std::vector<DeepCellId> under, bool on_wall) const;
    /// What a cell is of, for what comes down on it: a roof or a floor, with
    /// nothing firm somewhere under it, a wall, of which the top may give, or
    /// the ground, or as good. Asked for `now`, or as the search has it.
    enum class Bears : std::uint8_t { Floor, Wall, Ground };
    [[nodiscard]] Bears what_bears(const DeepCellId& cell, bool now) const;
    /// Does what it came down on stand, as in stands()?
    std::optional<bool> bears(const FallingPiece& piece, std::vector<DeepCellId> under);
    /// It goes on that way this fast.
    static void slow(FallingPiece& piece, const Hit& hit, double speed);
    /// Begins to work out what it hits there.
    void look_at_blow(const FallingPiece& piece, const Hit& hit);
    /// Is that what the blow was worked out for?
    [[nodiscard]] static bool is_same(const Blow& blow, const Hit& hit);
    /// Does what it hits stand? None if it is not known yet, or it is going.
    std::optional<bool> stands(const FallingPiece& piece, const Hit& hit);
    /// Is what it meets there, that way, far too thick for something thrown?
    [[nodiscard]] bool is_thick(const Contact& contact, const Vec3& ahead) const;
    void follow_blow(Blow& blow) const;
    void find_weakest(Blow& blow) const;
    /// What would be knocked out of a roof or a floor, and what that takes.
    void follow_down(Blow& blow) const;
    void strike(std::uint64_t by, Blow blow, std::vector<DeepCellId>& left);
    /// Knocked off a wall, it flies: a block for each cell of these.
    void fling(const FallingPiece& rims, const Vec3& ahead, double speed);
    class Breaking;  ///< where one does (cell_break.cpp)
    /// Does it break as it stops, against what it met turning over or, if
    /// none, straight down? Then it is the half nearer the edge, or the middle, and
    /// the other is in broken_.
    bool breaks(FallingPiece& piece, const Contact* contact);
    /// The half of what broke turning over, moved on that way, off the other, if
    /// there is room.
    void set_apart(FallingPiece& half, const Vec3& along) const;
    /// Some of its cells (and their blocks, if it has a body_), going on with this share of its speed.
    FallingPiece part_of(const FallingPiece& whole, std::vector<FallingPiece::Part> parts,
                         std::shared_ptr<const Body> body, double share);

    Cells& cells_;
    Loose& loose_;
    Bearing& bearing_;
    std::function<void()> begin_again_;
    std::function<void(std::span<const FallingPiece::Part>)> came_to_lie_;
    const DeepBall& ball_;
    const Matters& matters_;
    std::vector<FallingPiece> falling_;
    std::vector<FallingPiece> broken_;     ///< off those of falling_, to be with them after the step
    std::map<std::uint64_t, Blow> blows_;  ///< by the number of the piece that gives it
    std::optional<Blast> blast_;           ///< the last, until all is still
    std::optional<Vec3> watcher_;
    std::uint64_t number_ = 0;
    /// A piece about to be let loose, and its cells as they are to be written.
    struct Loosened {
        FallingPiece piece;
        std::vector<CellEdit> edits;
        KnownCells taken;
    };
    // The last, to be over before the rest is gone.
    std::optional<std::future<Loosened>> loosening_;
    std::vector<DeepCellId> written_meanwhile_;
    std::vector<std::future<Loosened>> kept_;  ///< not wanted any more, until they are over
};

}  // namespace sphorex::terrain::fall
