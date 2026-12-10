// Sphorex terrain — deterministic hashing and 3D gradient noise.
//
// Everything procedural in Sphorex is evaluated on 3D points (usually unit
// directions), never on latitude/longitude, so there are no seams and no
// singularities at the poles. All functions are pure: the same seed and the
// same point always give the same value on every platform.
#pragma once

#include "sphorex/types.hpp"

#include <cstdint>

namespace sphorex::terrain {

/// SplitMix64 finaliser: good bit diffusion, used to derive seeds and hashes.
[[nodiscard]] constexpr std::uint64_t mix64(std::uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

/// Derives an independent seed for a named sub-stream of a generator.
[[nodiscard]] constexpr std::uint64_t derive_seed(std::uint64_t seed, std::uint64_t stream) noexcept {
    return mix64(seed ^ mix64(stream + 0x632BE59BD9B4E019ull));
}

/// Seeded 3D gradient noise (Perlin style, quintic fade).
/// Output is roughly in [-1, 1] and is 0 at integer lattice points.
class GradientNoise {
public:
    explicit GradientNoise(std::uint64_t seed = 0) noexcept : seed_(mix64(seed)) {}

    [[nodiscard]] double operator()(const Vec3& p) const noexcept;

    /// Fractal sum of `octaves` layers (each `lacunarity` times the frequency
    /// and `gain` times the amplitude of the previous one), normalised so the
    /// result stays roughly in [-1, 1].
    [[nodiscard]] double fbm(const Vec3& p, int octaves, double lacunarity = 2.0,
                             double gain = 0.5) const noexcept;

private:
    std::uint64_t seed_;
};

}  // namespace sphorex::terrain
