// Sphorex terrain — deterministic 3D gradient noise.
//
// Everything procedural in Sphorex is evaluated on 3D points (usually unit
// directions), never on latitude/longitude, so there are no seams and no
// singularities at the poles. All functions are pure: the same seed and the
// same point always give the same value on every platform.
#pragma once

#include "sphorex/random.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace sphorex::terrain {

/// Seeded 3D gradient noise (Perlin style, quintic fade).
/// Output is roughly in [-1, 1] and is 0 at integer lattice points.
/// The largest value of GradientNoise (1.0026 measured over 2·10⁷ points),
/// and of its gradient per unit of the lattice (2.98), with some margin.
inline constexpr double kNoiseBound = 1.05;
inline constexpr double kNoiseSlope = 3.5;

/// The gradients at the corners of the last cell of the lattice a
/// GradientNoise was taken in: points near each other, in the same cell,
/// need not hash them again.
/// The x of no cell: 2^62 + 1, which no double is, so no point's floor
/// (even one too far for an int64, which converts to its least) is.
inline constexpr std::int64_t kNoNoiseCell = (std::int64_t{1} << 62) + 1;

struct NoiseCell {
    std::int64_t x = kNoNoiseCell, y = 0, z = 0;
    std::array<std::uint8_t, 8> gradients{};
};

/// As NoiseCell, for each of up to kLanes points taken together
/// (GradientNoise::operator()(points, cells, out)), point i in lane i: the
/// last cell each was in, with the gradients at its corners by axis, a lane
/// each, as the loops over all the points at once take them: the octaves of
/// a column, four at a time with AVX2, in 2.5 times less time than one by
/// one.
struct NoiseCells {
    static constexpr std::size_t kLanes = 64;
    using Lanes = std::array<double, kLanes>;
    // Not set but where x is: a lane is read only once its cell is known.
    std::array<std::int64_t, kLanes> x, y, z;
    std::array<Lanes, 8> gx, gy, gz;  ///< of corner dx + 2·dy + 4·dz
    NoiseCells() noexcept { x.fill(kNoNoiseCell); }
};

class GradientNoise {
public:
    explicit GradientNoise(std::uint64_t seed = 0) noexcept : seed_(mix64(seed)) {}

    [[nodiscard]] double operator()(const Vec3& p) const noexcept;
    /// The same, to the bit, keeping the gradients of the cell `p` is in
    /// (for this noise only: a cell for each).
    [[nodiscard]] double operator()(const Vec3& p, NoiseCell& cell) const noexcept;
    /// The noise at many points, into `out` (as many), each the same to the
    /// bit as operator()(points[i]), in less time than one by one: several
    /// are worked out at once.
    void operator()(std::span<const Vec3> points, std::span<double> out) const noexcept;
    /// The same, at NoiseCells::kLanes points at most, keeping the cell each
    /// is in in its lane of `cells` (for this noise only).
    void operator()(std::span<const Vec3> points, NoiseCells& cells, std::span<double> out) const noexcept;
    /// The noise of as many octaves as `shifts` (NoiseCells::kLanes at most)
    /// into `out`: octave k at base·f + shifts[k], f being `frequency`, then
    /// `lacunarity` times as much each (multiplied each time), the same to
    /// the bit as operator()(base * f + shifts[k]); all at once, keeping the
    /// cell of each in its lane of `cells`, if given (for these octaves of
    /// this noise only).
    void octaves(const Vec3& base, double frequency, double lacunarity, std::span<const Vec3> shifts,
                 std::span<double> out, NoiseCells* cells = nullptr) const noexcept;
    /// As octaves(), for three noises at once, into {x, y, z} of `out`
    /// (NoiseCells::kLanes / 3 octaves at most).
    friend void octaves3(const GradientNoise& x, const GradientNoise& y, const GradientNoise& z, const Vec3& base,
                         double frequency, double lacunarity, std::span<const Vec3> shifts, std::span<Vec3> out,
                         NoiseCells* cells) noexcept;

    /// Fractal sum of `octaves` layers (each `lacunarity` times the frequency
    /// and `gain` times the amplitude of the previous one), normalised so the
    /// result stays roughly in [-1, 1].
    [[nodiscard]] double fbm(const Vec3& p, int octaves, double lacunarity = 2.0,
                             double gain = 0.5) const noexcept;
    /// {x.fbm(), y.fbm(), z.fbm()} at one point, in less time than one by one
    /// (from three octaves; a fifth to a third less with five to twelve).
    friend Vec3 fbm3(const GradientNoise& x, const GradientNoise& y, const GradientNoise& z, const Vec3& p, int octaves,
                     double lacunarity, double gain) noexcept;

private:
    std::uint64_t seed_;
};

void octaves3(const GradientNoise& x, const GradientNoise& y, const GradientNoise& z, const Vec3& base,
              double frequency, double lacunarity, std::span<const Vec3> shifts, std::span<Vec3> out,
              NoiseCells* cells = nullptr) noexcept;
[[nodiscard]] Vec3 fbm3(const GradientNoise& x, const GradientNoise& y, const GradientNoise& z, const Vec3& p,
                        int octaves, double lacunarity = 2.0, double gain = 0.5) noexcept;

}  // namespace sphorex::terrain
