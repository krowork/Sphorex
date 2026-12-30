// The explosions: "Blasts" of cell_fall.hpp.
#pragma once

#include "cell_pieces.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sphorex::terrain::fall {

class Blasts {
public:
    Blasts(const Cells& cells, Pieces& pieces)
        : cells_(cells), pieces_(pieces), ball_(cells.ball()), matters_(cells.matters()) {}

    /// CellFall::crater().
    [[nodiscard]] std::vector<DeepCellId> crater(const Vec3& place, double tnt_kg) const;
    /// Throws some of what the crater held, and is to push what is around.
    void exploded(const Vec3& place, double tnt_kg, std::span<const FallingPiece::Part> crater);
    [[nodiscard]] bool done() const noexcept { return gusts_.empty(); }
    /// Goes on with the first gust. False if there is none.
    bool look(std::vector<DeepCellId>& left);
    /// What it was working out is not so any more.
    void forget_blow() {
        if (!gusts_.empty()) gusts_.front().blow.reset();
    }

private:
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
        std::optional<Pieces::Blow> blow;     ///< on the last of those met
    };

    void throw_out(const Vec3& place, double kg, std::span<const FallingPiece::Part> crater);
    void follow_ray(Gust& gust) const;
    /// Begins with the next of what it met. False if there is no more.
    bool push_next(Gust& gust) const;
    /// How fast a gust has what would break off turn (radians a second), if it
    /// is enough to break it.
    [[nodiscard]] std::optional<double> pushed(const Gust& gust, const Pieces::Blow& blow) const;

    const Cells& cells_;
    Pieces& pieces_;
    const DeepBall& ball_;
    const Matters& matters_;
    std::vector<Gust> gusts_;  ///< the first is being worked out
};

}  // namespace sphorex::terrain::fall
