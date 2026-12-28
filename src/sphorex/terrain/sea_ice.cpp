#include "sphorex/terrain/sea_ice.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace sphorex::terrain {

namespace {

/// Up to what difference of the distances to the two nearest middles, in
/// floes, there is water when there is hardly any ice; none when all is.
constexpr double kLead = 0.2;
/// The leads leave exp(−this · their width) of the floes (measured:
/// tests/test_sea_ice.cpp).
constexpr double kLeadShare = 3.9;

/// The finaliser of SplitMix64.
std::uint64_t mixed(std::uint64_t h) noexcept {
    h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ull;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebull;
    return h ^ (h >> 31);
}

std::uint64_t next(std::uint64_t h, std::uint64_t with) noexcept { return mixed((h + 0x9e3779b97f4a7c15ull) ^ with); }

/// 21 bits of a hash as a number in [0, 1).
double unit(std::uint64_t bits) noexcept { return static_cast<double>(bits & 0x1fffffu) / 2097152.0; }

}  // namespace

void SeaIce::set(Cover cover) {
    const std::lock_guard<std::mutex> lock(mutex_);
    cover_ = cover ? std::make_shared<const Cover>(std::move(cover)) : nullptr;
    ++version_;
}

double SeaIce::cover(const Vec3& dir) const {
    std::shared_ptr<const Cover> cover;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        cover = cover_;
    }
    return cover ? std::clamp((*cover)(dir), 0.0, 1.0) : 0.0;
}

bool SeaIce::frozen(const Vec3& dir, double sea_radius, double cell_m) const {
    const double share = cover(dir);
    if (share <= 0.0) return false;
    if (cell_m > kFloeCellM) {
        std::uint64_t h = 0;
        for (const double x : {dir.x, dir.y, dir.z}) h = next(h, std::bit_cast<std::uint64_t>(x + 0.0));
        return unit(h) < share;
    }
    const std::array<double, 3> at{dir.x * sea_radius / kFloeM, dir.y * sea_radius / kFloeM, dir.z * sea_radius / kFloeM};
    const std::array<double, 3> cube{std::floor(at[0]), std::floor(at[1]), std::floor(at[2])};
    double nearest = std::numeric_limits<double>::infinity(), second = nearest, chance = 0.0;
    for (int i = 0; i < 27; ++i) {
        const std::array<double, 3> c{cube[0] + i % 3 - 1, cube[1] + i / 3 % 3 - 1, cube[2] + i / 9 - 1};
        std::uint64_t h = 0;
        for (const double x : c) h = next(h, static_cast<std::uint64_t>(static_cast<std::int64_t>(x)));
        // Its middle, off the cube's by up to 0.35 each way.
        double d = 0.0;
        for (std::size_t k = 0; k < 3; ++k) {
            const double off = c[k] + 0.15 + 0.7 * unit(h >> (21 * k)) - at[k];
            d += off * off;
        }
        d = std::sqrt(d);
        if (d < nearest) {
            second = std::exchange(nearest, d);
            chance = unit(mixed(h));
        } else {
            second = std::min(second, d);
        }
    }
    const double lead = kLead * (1.0 - share);
    // As many floes more as the leads take.
    return second - nearest > lead && chance < share * std::exp(kLeadShare * lead);
}

}  // namespace sphorex::terrain
