// A piece of very many fine cells as the blocks it is of: what it weighs and
// where, for how it falls, turns over, hits and breaks. "Fine cells" of
// cell_fall.hpp.
#pragma once

#include "cell_fall_parts.hpp"
#include "sphorex/terrain/cell_fall.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace sphorex::terrain::fall {

struct Body {
    /// Of more cells than this, if they are thinner than kFineM, it has one.
    static constexpr std::size_t kManyParts = 20'000;
    static constexpr double kFineM = 0.25;
    static constexpr double kBlockM = 0.3;  ///< at least as thick
    /// The larger the piece, the larger its blocks, for there to be about so many
    /// of them at most, if they were full; but none is thicker than this.
    static constexpr std::size_t kMostLumps = 16'000;
    static constexpr double kMostBlockM = 1.3;
    /// With no more parts than this, what broke off is put in blocks of its own size.
    static constexpr std::size_t kFewParts = 300'000;

    /// What is of the piece in a block, before it fell.
    struct Lump {
        DeepCellId block;    ///< base, and path and shell shifted
        Vec3 middle;         ///< of its weight
        Vec3 firm_middle;    ///< of what is firm in it
        Vec3 far;            ///< of its firm cells, one about the farthest from the middle of the piece
        double tonnes = 0.0;
        double weight = 0.0;      ///< in whole cells of water
        double firm_weight = 0.0, wood_weight = 0.0;
        double volume = 0.0;      ///< of what is firm (m³)
        double strength = 0.0, bend = 0.0;  ///< of its materials (Matter), by their volume
        std::uint32_t lowest = 0xFFFFFFFFu, highest = 0;  ///< shells
        [[nodiscard]] bool is_firm() const noexcept { return volume > 0.0; }
    };
    std::vector<Lump> lumps;
    /// From which of the parts on they are of which lump, until the next.
    struct Run {
        std::uint32_t first = 0, lump = 0;
    };
    std::vector<Run> runs;
    double block_m = 0.0;
    int finer = 0;  ///< finer_of()
    double tonnes = 0.0;
    std::uint32_t lowest = 0xFFFFFFFFu, highest = 0;  ///< shells

    /// How many times a block is halved to be of cells: the smallest, and those of
    /// a piece of so many parts.
    [[nodiscard]] static int finer_of(const DeepBall& ball);
    [[nodiscard]] static int finer_of(const DeepBall& ball, std::size_t parts);
    [[nodiscard]] static DeepCellId block_of(DeepCellId cell, int finer) noexcept {
        cell.path >>= 2 * finer;
        cell.shell >>= finer;
        return cell;
    }
    [[nodiscard]] static bool is_for(const DeepBall& ball, std::size_t parts) {
        return parts > kManyParts && ball.shell_thickness() < kFineM;
    }
    /// Those over each other in `parts` one after the other. The same whatever
    /// the number of threads.
    [[nodiscard]] static std::shared_ptr<const Body> of(const DeepBall& ball, const Matters& matters,
                                                        std::span<const FallingPiece::Part> parts);
    /// The lumps that `takes`, and which of those parts are of them.
    struct Half {
        std::vector<FallingPiece::Part> parts;
        std::shared_ptr<const Body> body;
    };
    [[nodiscard]] Half half(std::span<const FallingPiece::Part> parts, const std::vector<char>& takes, char which) const;

private:
    void add_up();
};

/// A place that came some cells down.
[[nodiscard]] inline Vec3 come_down(const DeepBall& ball, const Vec3& place, std::uint32_t cells) {
    const double r = place.length();
    return place * ((r - cells * ball.shell_thickness()) / r);
}

}  // namespace sphorex::terrain::fall
