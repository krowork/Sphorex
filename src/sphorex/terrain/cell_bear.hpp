// Whether what stands bears its own weight, weighed a cell at a time:
// "Weight" of cell_fall.hpp.
#pragma once

#include "cell_loose.hpp"
#include "cell_mechanics.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sphorex::terrain::fall {

class Bearing {
public:
    Bearing(Cells& cells, Loose& loose);
    /// In cells that tell a neck of a trunk, what stands on wood is pushed by the
    /// wind, as if its weight were aside by this much of how high it is over there.
    static constexpr double kSway = 0.1;

    /// A cell may bear more than it did, or what is joined to it less.
    void bear(const DeepCellId& cell);
    /// What was being weighed is not as it was: from its beginning.
    void begin_again();
    [[nodiscard]] bool done() const noexcept {
        return hang_seeds_.empty() && stand_seeds_.empty() && !hanging_ && !standing_;
    }
    /// Weighs one more cell of what is to be, and adds to `left` those that
    /// crumble. False if nothing is.
    bool look(std::vector<DeepCellId>& left);
    /// Those beside cells that are no more are to be looked at.
    void look_beside(const std::vector<DeepCellId>& gone);

private:
    /// What has nothing under it, joined to a cell: in runs, those of a column
    /// one over the other.
    struct Hanging {
        struct Run {
            std::vector<DeepCellId> cells;  ///< from the lowest
            double tonnes = 0.0;
            Vec3 place;         ///< all at one height
            double side = 0.0;  ///< of its cells (m)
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
        DeepCellId from;
        std::vector<DeepCellId> cells;
        std::vector<char> ground;  ///< is each of them? What it is joined to is not followed
        std::vector<std::vector<std::uint32_t>> joined;
        std::unordered_map<DeepCellId, std::uint32_t> index;
        std::set<DeepCellId, Highest> next;
    };

    /// The cells of a level joined to each other, being looked at.
    struct Level {
        std::vector<DeepCellId> cells;
        std::unordered_set<DeepCellId> in;
        std::size_t looked = 0;
        std::size_t sampled = 0, deep = 0;  ///< of some of them, those firm far down
        std::optional<DeepCellId> low;        ///< how far down it is known to be, of the one now
        std::uint32_t down = 0;
    };

    /// The run a firm cell is of (-1: it stands).
    std::int32_t run_of(Hanging& hanging, const DeepCellId& cell) const;
    void follow_hanging(Hanging& hanging);
    void weigh_hanging(Hanging& hanging);
    /// Is it of the ground: of a level that is wide, and firm far down?
    /// None if it is not known yet: level_ is to be followed.
    std::optional<bool> grounded(const DeepCellId& cell);
    void follow_level();
    void follow_standing(Standing& standing, std::vector<DeepCellId>& left);
    void weigh_standing(Standing& standing, std::vector<DeepCellId>& left);

    Cells& cells_;
    Loose& loose_;
    const DeepBall& ball_;
    const Matters& matters_;
    /// What stands is weighed up to so many cells.
    static constexpr std::size_t kMostStanding = std::size_t{1} << 15;
    std::size_t most_standing_;
    bool sways_ = false;
    /// CellFall::kWidest and kFooted, as many metres as in cells of kCellM: a
    /// trunk is no ground however fine it is.
    static constexpr double kLeastScaledM = 0.25;
    std::size_t widest_ = CellFall::kWidest;
    std::uint32_t footed_ = CellFall::kFooted;
    Seeds hang_seeds_, stand_seeds_;               ///< to be weighed
    std::unordered_map<DeepCellId, bool> ground_;  ///< those looked at (grounded())
    std::optional<Level> level_;
    std::optional<Hanging> hanging_;
    std::optional<Standing> standing_;
};

}  // namespace sphorex::terrain::fall
