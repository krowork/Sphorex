// Which cell of the ball a place is in, asked for one place after another near
// it: DeepBall::locate() goes down from the top of the ball each time, and this
// from a quad that held the last, by its quarters, kept once worked out.
#pragma once

#include "../quarter_holding.hpp"
#include "sphorex/deep_ball.hpp"
#include "sphorex/quad_grid.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>

namespace sphorex::terrain::fall {

/// For one thread. The ball must outlive it.
class Locator {
public:
    explicit Locator(const DeepBall& ball) : ball_(ball) {}

    /// As DeepBall::locate().
    [[nodiscard]] std::optional<DeepCellId> locate(const Vec3& place) {
        const double r = place.length();
        const std::optional<std::uint32_t> shell = ball_.shell_of(r);
        if (!shell) return std::nullopt;
        const int depth = ball_.shell_depth(*shell);
        if (r <= 0.0 || quad_bits(depth) / 2 <= kLarger[0]) return ball_.locate(place);
        const Vec3 dir = (place / r).normalized();  // to the bit as quad_holding() has it
        for (std::size_t k = 0; k < held_.size(); ++k) {
            const int over = depth - 2 * kLarger[k];
            if (held_[k].depth == over && is_within(held_[k].in.quad, dir)) continue;
            // In the one before, or from the top.
            const QuadHolding in = k == 0 ? quad_holding(dir, over) : quarters_of(held_[k - 1]).holding(dir);
            if (!is_within(in.quad, dir)) return ball_.locate(place);
            held_[k] = {in, over};
        }
        DeepCellId id;
        id.shell = *shell;
        id.depth = static_cast<std::uint8_t>(depth);
        id.base = held_.back().in.path.base;
        id.path = quarters_of(held_.back()).holding(dir).path.path;
        return id;
    }

private:
    /// The quads kept are so many quarterings larger than a cell.
    static constexpr std::array<int, 3> kLarger = {9, 6, 3};
    /// A place this near a side, for the size of the quad, is located from the
    /// top: one on a side goes to one of the two, always the same.
    static constexpr double kBySide = 1e-6;

    [[nodiscard]] static bool is_within(const SphericalQuad& quad, const Vec3& dir) {
        for (std::size_t e = 0; e < 4; ++e) {
            const Vec3 &a = quad.at[e], &b = quad.at[(e + 1) % 4];
            // From the corner, for so small a quad not to be lost in the rounding.
            const Vec3 along = b - a;
            if (dot(cross(a, along), dir - a) <= kBySide * along.length_squared()) return false;
        }
        return true;
    }

    /// Those that held the last place, the larger first.
    struct Held {
        QuadHolding in;
        int depth = -1;
    };
    /// The quarters of one of those, of each of these and so on, down to the
    /// next or to the cells: each four worked out when a place in them is first
    /// asked for.
    struct Quarters {
        /// 1 + 4 + 16, those of a quad's quarter k at 4 times where it is, + 1 + k.
        static constexpr std::size_t kQuads = 21;
        static constexpr int kDown = 3;
        static_assert(kLarger[0] - kLarger[1] == kDown && kLarger[1] - kLarger[2] == kDown && kLarger[2] == kDown);
        QuadHolding whole;
        std::uint32_t made = 0;  ///< a bit for each
        std::array<std::array<SphericalQuad, 4>, kQuads> of;

        /// As quad_holding(), kDown quarterings finer, to the bit: the same middles tell.
        [[nodiscard]] QuadHolding holding(const Vec3& dir) {
            QuadPath path = whole.path;
            std::size_t at = 0;
            const SphericalQuad* quad = &whole.quad;
            for (int k = 0; k < kDown; ++k) {
                std::array<SphericalQuad, 4>& four = of[at];
                if ((made >> at & 1u) == 0) {
                    four = quad->quarters();
                    made |= 1u << at;
                }
                // The quarter at corner e has the middle of edge e next, and then that of the quad.
                const auto side = [&](std::uint32_t e) -> const Vec3& { return four[quad_digit(e)].at[(e + 1) % 4]; };
                const std::uint64_t digit = quad_digit(detail::quarter_holding(four[quad_digit(0)].at[2], side, dir));
                path.path = path.path << 2 | digit;
                quad = &four[digit];
                at = 4 * at + 1 + digit;
            }
            return {path, *quad};
        }
    };
    [[nodiscard]] Quarters& quarters_of(const Held& held) {
        const DeepCellId key{held.in.path.path, 0, held.in.path.base, static_cast<std::uint8_t>(held.depth)};
        if (quarters_.size() >= kMostKept && !quarters_.contains(key)) quarters_.clear();
        std::unique_ptr<Quarters>& its = quarters_[key];
        if (!its) {
            its = std::make_unique<Quarters>();
            its->whole = held.in;
        }
        return *its;
    }

    /// Of some 9 KB each.
    static constexpr std::size_t kMostKept = 512;
    const DeepBall& ball_;
    std::array<Held, 3> held_;
    std::unordered_map<DeepCellId, std::unique_ptr<Quarters>> quarters_;
};

}  // namespace sphorex::terrain::fall
