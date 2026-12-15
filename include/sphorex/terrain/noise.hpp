// Sphorex terrain — deterministic 3D gradient noise.
//
// Everything procedural in Sphorex is evaluated on 3D points (usually unit
// directions), never on latitude/longitude, so there are no seams and no
// singularities at the poles. All functions are pure: the same seed and the
// same point always give the same value on every platform.
#pragma once

#include "sphorex/random.hpp"
#include "sphorex/types.hpp"

#include <cstdint>

namespace sphorex::terrain {

/// Seeded 3D gradient noise (Perlin style, quintic fade).
/// Output is roughly in [-1, 1] and is 0 at integer lattice points.
/// The largest value of GradientNoise (1.0026 measured over 2·10⁷ points),
/// and of its gradient per unit of the lattice (2.98), with some margin.
inline constexpr double kNoiseBound = 1.05;
inline constexpr double kNoiseSlope = 3.5;

class GradientNoise {
public:
    explicit GradientNoise(std::uint64_t seed = 0) noexcept : seed_(mix64(seed)) {}

    [[nodiscard]] double operator()(const Vec3& p) const noexcept;

    /// Fractal sum of `octaves` layers (each `lacunarity` times the frequency
    /// and `gain` times the amplitude of the previous one), normalised so the
    /// result stays roughly in [-1, 1].
    [[nodiscard]] double fbm(const Vec3& p, int octaves, double lacunarity = 2.0,
                             double gain = 0.5) const noexcept;
    /// {x.fbm(), y.fbm(), z.fbm()} at one point, in less time than one by one.
    friend Vec3 fbm3(const GradientNoise& x, const GradientNoise& y, const GradientNoise& z, const Vec3& p, int octaves,
                     double lacunarity, double gain) noexcept;

private:
    std::uint64_t seed_;
};

[[nodiscard]] Vec3 fbm3(const GradientNoise& x, const GradientNoise& y, const GradientNoise& z, const Vec3& p,
                        int octaves, double lacunarity = 2.0, double gain = 0.5) noexcept;

}  // namespace sphorex::terrain
