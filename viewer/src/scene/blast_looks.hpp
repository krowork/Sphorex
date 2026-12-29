// Sphorex Viewer — how the explosions look: a flash, fire that rises and goes
// out, and the dust that they throw up, as round puffs. They follow from the
// place, the charge and the time alone. Free of any windowing dependency.
#pragma once

#include <sphorex/sphorex.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace sphorex::viewer {

/// An explosion: where, and of how many kilograms of TNT.
struct Blast {
    Vec3 place;
    double kg = 0.0;
};

class BlastLooks {
public:
    /// A round puff, thinner towards its edge.
    struct Puff {
        Vec3 place;
        double radius = 0.0;            ///< m
        std::array<double, 3> color{};  ///< 0 … 1 each
        double strength = 0.0;          ///< 0 … 1
        bool shines = false;            ///< by itself, whatever the light
    };

    void add(const Blast& blast);
    /// Some seconds more; those over are gone.
    void advance(double seconds);
    [[nodiscard]] bool empty() const noexcept { return going_.empty(); }
    /// Those of the blasts whose place `seen` says is in sight, the farthest from the eye first.
    template <typename Seen>
    [[nodiscard]] std::vector<Puff> puffs(const Vec3& eye, const Seen& seen) const {
        std::vector<Puff> out;
        for (const Going& g : going_) {
            if (seen(g.blast.place)) add_puffs(g, out);
        }
        sort_far_first(out, eye);
        return out;
    }

    static constexpr double kFlashS = 0.12;
    static constexpr double kFireS = 0.7;
    static constexpr double kDustS = 5.0;
    /// At most so many at once: the oldest goes.
    static constexpr std::size_t kMost = 8;

private:
    struct Going {
        Blast blast;
        std::uint64_t seed = 0;
        double t = 0.0;
    };
    static void add_puffs(const Going& going, std::vector<Puff>& out);
    static void sort_far_first(std::vector<Puff>& puffs, const Vec3& eye);
    std::vector<Going> going_;
    std::uint64_t count_ = 0;
};

}  // namespace sphorex::viewer
