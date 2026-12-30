// How the explosions look: see blast_looks.hpp.
#include "scene/blast_looks.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

namespace sphorex::viewer {

void BlastLooks::add(const Blast& blast) {
    if (going_.size() >= kMost) going_.erase(going_.begin());
    going_.push_back({blast, ++count_, 0.0});
}

void BlastLooks::advance(double seconds) {
    for (Going& g : going_) g.t += seconds;
    std::erase_if(going_, [](const Going& g) { return g.t >= kDustS; });
}

void BlastLooks::add_puffs(const Going& g, std::vector<Puff>& out) {
    constexpr int kDust = 48, kFire = 14;
    const double size = std::cbrt(std::max(0.0, g.blast.kg));  // as the crater, by the cube root
    const Vec3 up = g.blast.place.normalized();
    const Vec3 side = cross(up, std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}).normalized();
    const Vec3 other = cross(up, side);
    Random random(g.seed);  // the same each frame
    for (int i = 0; i < kDust; ++i) {
        const double around = random.uniform(0.0, 2.0 * std::numbers::pi), out_by = random.uniform(0.2, 1.0);
        const double high = random.uniform(0.3, 1.0) * (1.4 - out_by), wide = random.uniform(0.16, 0.38);
        const double lasts = kDustS * random.uniform(0.6, 1.0), shade = random.uniform(0.75, 1.2);
        if (g.t >= lasts) continue;
        // Thrown out, soon slow, and it spreads and settles.
        const double gone = 1.0 - std::exp(-g.t / 0.35);
        const Vec3 way = side * std::cos(around) + other * std::sin(around);
        const Vec3 place = g.blast.place + way * (1.5 * size * out_by * gone) +
                           up * (size * high * 1.6 * gone * (1.0 - 0.35 * g.t / kDustS));
        const double left = 1.0 - g.t / lasts;
        out.push_back({place, size * wide * (0.4 + 0.9 * gone + 0.12 * g.t),
                       {0.50 * shade, 0.44 * shade, 0.36 * shade}, 0.42 * left * left * std::min(1.0, g.t / 0.06), false});
    }
    for (int i = 0; i < kFire; ++i) {
        const double around = random.uniform(0.0, 2.0 * std::numbers::pi), out_by = random.uniform(0.0, 0.7);
        const double high = random.uniform(0.1, 0.9), lasts = kFireS * random.uniform(0.6, 1.0);
        if (g.t >= lasts) continue;
        const double at = g.t / lasts, gone = 1.0 - std::exp(-g.t / 0.12);
        const Vec3 place = g.blast.place + (side * std::cos(around) + other * std::sin(around)) * (size * out_by * gone) +
                           up * (size * high * (0.2 + 0.7 * gone));
        // From near white to a dull red.
        out.push_back({place, size * (0.18 + 0.27 * gone), {1.0, 0.85 - 0.6 * at, 0.45 * (1.0 - at) * (1.0 - at)},
                       0.85 * (1.0 - at), true});
    }
    if (g.t < kFlashS) {
        out.push_back({g.blast.place + up * (0.3 * size), 3.0 * size, {1.0, 0.97, 0.85}, 1.0 - g.t / kFlashS, true});
    }
}

std::vector<BlastLooks::Puff> BlastLooks::puffs(const Vec3& eye) const {
    std::vector<Puff> out;
    for (const Going& g : going_) add_puffs(g, out);
    std::ranges::stable_sort(out, std::greater<>{}, [&](const Puff& p) { return (p.place - eye).length_squared(); });
    return out;
}

}  // namespace sphorex::viewer
