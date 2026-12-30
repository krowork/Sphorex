// The explosions: "Blasts" of cell_fall.hpp.
#pragma once

#include "cell_pieces.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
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
        /// What was firm where its crater is: the gas is still held by it.
        std::unordered_set<DeepCellId> dug;
        bool held = false;       ///< is the ray past what holds that?
        double room = 0.0;       ///< what the rays up go through until then (m³)
        double shut = 0.0;       ///< of all there is over it, how much holds it
        /// The cells of ceilings over it and of floors under it that they met.
        struct Sheet {
            DeepCellId cell;
            bool over = false;
        };
        std::vector<Sheet> sheets;
        std::vector<std::pair<double, DeepCellId>> met;  ///< how far, the nearest last once all are
        bool sorted = false;
        std::unordered_set<DeepCellId> seen;  ///< of what was looked at already
        std::optional<Pieces::Blow> blow;     ///< on the last of those met
    };

    void throw_out(const Vec3& place, double kg, std::span<const FallingPiece::Part> crater);
    void follow_ray(Gust& gust) const;
    /// All of a ceiling or a floor that faces it, the nearest: the top of each
    /// column. None if it is too thick there.
    [[nodiscard]] std::vector<DeepCellId> spread_out(const Gust& gust, const Gust::Sheet& from) const;
    /// How fast it has what would be sheared out of one go, up or down (m/s),
    /// if it is enough to break it.
    [[nodiscard]] std::optional<double> lifted(const Gust& gust, const Pieces::Blow& blow, bool up) const;
    /// Goes on with the last of the sheets.
    void look_at_sheet(Gust& gust, std::vector<DeepCellId>& left);
    /// Throws what it lifts in blocks, as many as may fly; the rest falls.
    void throw_up(const Gust& gust, const FallingPiece& sheet, double speed);
    using Held = std::unordered_map<DeepCellId, const FallingPiece::Part*>;
    /// Takes up to so many joined to one out of those there are, it too.
    [[nodiscard]] std::vector<FallingPiece::Part> block_of(Held& held, const DeepCellId& first, std::size_t cells) const;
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
