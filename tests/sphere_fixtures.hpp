// Helpers shared by the tests of the geometric core.
#pragma once

#include <sphorex/math_geo.hpp>

#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

namespace sphorex_test {

/// Uniformly distributed random directions on the sphere (fixed seed).
inline std::vector<sphorex::Vec3> random_directions(std::size_t count, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::normal_distribution<double> gauss(0.0, 1.0);
    std::vector<sphorex::Vec3> out;
    out.reserve(count);
    while (out.size() < count) {
        const sphorex::Vec3 v{gauss(rng), gauss(rng), gauss(rng)};
        if (v.length() > 1e-6) out.push_back(v.normalized());
    }
    return out;
}

}  // namespace sphorex_test
