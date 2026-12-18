#include "sphorex/terrain/noise.hpp"

#include "../simd.hpp"

#include <algorithm>
#include <cmath>

namespace sphorex::terrain {

namespace {

double fade(double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }

double lerp(double a, double b, double t) { return a + t * (b - a); }

/// Perlin's 12 edge gradients (4 of them repeated to make 16 entries). From a
/// table, as which one comes next cannot be predicted: a branch on it costs
/// more than the products by 0 and ±1.
constexpr double kGradients[16][3] = {
    {1, 1, 0}, {-1, 1, 0}, {1, -1, 0}, {-1, -1, 0}, {1, 0, 1},  {-1, 0, 1}, {1, 0, -1}, {-1, 0, -1},
    {0, 1, 1}, {0, -1, 1}, {0, 1, -1}, {0, -1, -1}, {1, 1, 0},  {0, -1, 1}, {-1, 1, 0}, {0, -1, -1},
};

/// Dot product of the offset (x, y, z) with the gradient of a hash.
double gradient(std::uint64_t hash, double x, double y, double z) {
    const double* g = kGradients[hash & 15u];
    return g[0] * x + g[1] * y + g[2] * z;
}

/// Where a point falls on the lattice: what noises of any seed share there.
struct Lattice {
    double x, y, z;             ///< offset from the corner below
    double u, v, w;             ///< their fades
    std::uint64_t column[2];    ///< hash of the corners' x
    std::uint64_t row[2][2];    ///< hash of their y and z

    explicit Lattice(const Vec3& p) {
        const double fx = std::floor(p.x);
        const double fy = std::floor(p.y);
        const double fz = std::floor(p.z);
        const auto ix = static_cast<std::int64_t>(fx);
        const auto iy = static_cast<std::int64_t>(fy);
        const auto iz = static_cast<std::int64_t>(fz);
        x = p.x - fx;
        y = p.y - fy;
        z = p.z - fz;
        u = fade(x);
        v = fade(y);
        w = fade(z);
        for (std::int64_t d = 0; d < 2; ++d) {
            column[d] = static_cast<std::uint64_t>(ix + d) * 0x9E3779B97F4A7C15ull;
            const std::uint64_t hz = mix64(static_cast<std::uint64_t>(iz + d) * 0x165667B19E3779F9ull);
            for (std::int64_t e = 0; e < 2; ++e) {
                row[e][d] = mix64(static_cast<std::uint64_t>(iy + e) * 0xC2B2AE3D27D4EB4Full ^ hz);
            }
        }
    }

    /// The noise of a seed there.
    [[nodiscard]] double noise(std::uint64_t seed) const {
        auto corner = [&](int dx, int dy, int dz) {
            return gradient(mix64(seed ^ column[dx] ^ row[dy][dz]), x - dx, y - dy, z - dz);
        };
        const double x00 = lerp(corner(0, 0, 0), corner(1, 0, 0), u);
        const double x10 = lerp(corner(0, 1, 0), corner(1, 1, 0), u);
        const double x01 = lerp(corner(0, 0, 1), corner(1, 0, 1), u);
        const double x11 = lerp(corner(0, 1, 1), corner(1, 1, 1), u);
        return lerp(lerp(x00, x10, v), lerp(x01, x11, v), w);
    }
};

/// The octaves of fbm(): add(amplitude, point) for each. Returns the sum of
/// their amplitudes.
template <class Add>
double for_octaves(const Vec3& p, int octaves, double lacunarity, double gain, Add&& add) {
    double norm = 0.0;
    double amplitude = 1.0;
    double frequency = 1.0;
    for (int o = 0; o < octaves; ++o) {
        // A fixed per-octave offset decorrelates the octaves at the origin.
        const double shift = 17.31 * static_cast<double>(o);
        add(amplitude, p * frequency + Vec3{shift, -shift, 0.5 * shift});
        norm += amplitude;
        amplitude *= gain;
        frequency *= lacunarity;
    }
    return norm;
}

/// Hashes the gradients at the corners of the cell (ix, iy, iz) of the
/// lattice for a seed into `cell`.
void hash_corners(std::uint64_t seed, std::int64_t ix, std::int64_t iy, std::int64_t iz, NoiseCell& cell) {
    std::uint64_t column[2];
    std::uint64_t row[2][2];
    for (std::int64_t d = 0; d < 2; ++d) {
        column[d] = static_cast<std::uint64_t>(ix + d) * 0x9E3779B97F4A7C15ull;
        const std::uint64_t hz = mix64(static_cast<std::uint64_t>(iz + d) * 0x165667B19E3779F9ull);
        for (std::int64_t e = 0; e < 2; ++e) {
            row[e][d] = mix64(static_cast<std::uint64_t>(iy + e) * 0xC2B2AE3D27D4EB4Full ^ hz);
        }
    }
    for (int n = 0; n < 8; ++n) {
        const int dx = n & 1, dy = (n >> 1) & 1, dz = (n >> 2) & 1;
        cell.gradients[static_cast<std::size_t>(n)] = static_cast<std::uint8_t>(mix64(seed ^ column[dx] ^ row[dy][dz]) & 15u);
    }
    cell.x = ix;
    cell.y = iy;
    cell.z = iz;
}

}  // namespace

double GradientNoise::operator()(const Vec3& p) const noexcept { return Lattice(p).noise(seed_); }

double GradientNoise::operator()(const Vec3& p, NoiseCell& cell) const noexcept {
    // As Lattice, with the corners' hashes kept.
    const double fx = std::floor(p.x);
    const double fy = std::floor(p.y);
    const double fz = std::floor(p.z);
    const auto ix = static_cast<std::int64_t>(fx);
    const auto iy = static_cast<std::int64_t>(fy);
    const auto iz = static_cast<std::int64_t>(fz);
    if (ix != cell.x || iy != cell.y || iz != cell.z) hash_corners(seed_, ix, iy, iz, cell);
    const double x = p.x - fx;
    const double y = p.y - fy;
    const double z = p.z - fz;
    const double u = fade(x);
    const double v = fade(y);
    const double w = fade(z);
    auto corner = [&](int dx, int dy, int dz) {
        return gradient(cell.gradients[static_cast<std::size_t>(dx + 2 * dy + 4 * dz)], x - dx, y - dy, z - dz);
    };
    const double x00 = lerp(corner(0, 0, 0), corner(1, 0, 0), u);
    const double x10 = lerp(corner(0, 1, 0), corner(1, 1, 0), u);
    const double x01 = lerp(corner(0, 0, 1), corner(1, 0, 1), u);
    const double x11 = lerp(corner(0, 1, 1), corner(1, 1, 1), u);
    return lerp(lerp(x00, x10, v), lerp(x01, x11, v), w);
}

namespace {

/// The gradients of kGradients by axis, for the loops over many points.
constexpr auto gradient_axis(std::size_t axis) {
    std::array<double, 16> out{};
    for (std::size_t i = 0; i < 16; ++i) out[i] = kGradients[i][axis];
    return out;
}
constexpr std::array<double, 16> kGradientX = gradient_axis(0);
constexpr std::array<double, 16> kGradientY = gradient_axis(1);
constexpr std::array<double, 16> kGradientZ = gradient_axis(2);

/// The noise of up to NoiseCells::kLanes points (`count`), as
/// operator()(p, cell) does each: the same operations in the same order, so
/// the same to the bit, but in three loops, the first and the last over all
/// the points at once (simd.hpp) and the one between, which hashes the cells
/// that change, one by one.
SPHOREX_WIDE void noise_lanes(std::uint64_t seed, const Vec3* points, std::size_t count, NoiseCells& cells,
                              double* out) {
    constexpr std::size_t kLanes = NoiseCells::kLanes;
    double x[kLanes], y[kLanes], z[kLanes];
    double fx[kLanes], fy[kLanes], fz[kLanes];
    SPHOREX_EACH_APART
    for (std::size_t i = 0; i < count; ++i) {
        fx[i] = std::floor(points[i].x);
        fy[i] = std::floor(points[i].y);
        fz[i] = std::floor(points[i].z);
        x[i] = points[i].x - fx[i];
        y[i] = points[i].y - fy[i];
        z[i] = points[i].z - fz[i];
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto ix = static_cast<std::int64_t>(fx[i]);
        const auto iy = static_cast<std::int64_t>(fy[i]);
        const auto iz = static_cast<std::int64_t>(fz[i]);
        if (ix == cells.x[i] && iy == cells.y[i] && iz == cells.z[i]) continue;
        NoiseCell cell;
        hash_corners(seed, ix, iy, iz, cell);
        for (std::size_t n = 0; n < 8; ++n) {
            const std::uint8_t g = cell.gradients[n];
            cells.gx[n][i] = kGradientX[g];
            cells.gy[n][i] = kGradientY[g];
            cells.gz[n][i] = kGradientZ[g];
        }
        cells.x[i] = ix;
        cells.y[i] = iy;
        cells.z[i] = iz;
    }
    SPHOREX_EACH_APART
    for (std::size_t i = 0; i < count; ++i) {
        const double u = fade(x[i]);
        const double v = fade(y[i]);
        const double w = fade(z[i]);
        const double x1 = x[i] - 1.0, y1 = y[i] - 1.0, z1 = z[i] - 1.0;
        // As gradient(): g[0]·x + g[1]·y + g[2]·z, of the corner n.
        const auto corner = [&](std::size_t n, double cx, double cy, double cz) {
            return cells.gx[n][i] * cx + cells.gy[n][i] * cy + cells.gz[n][i] * cz;
        };
        const double x00 = lerp(corner(0, x[i], y[i], z[i]), corner(1, x1, y[i], z[i]), u);
        const double x10 = lerp(corner(2, x[i], y1, z[i]), corner(3, x1, y1, z[i]), u);
        const double x01 = lerp(corner(4, x[i], y[i], z1), corner(5, x1, y[i], z1), u);
        const double x11 = lerp(corner(6, x[i], y1, z1), corner(7, x1, y1, z1), u);
        out[i] = lerp(lerp(x00, x10, v), lerp(x01, x11, v), w);
    }
}

}  // namespace

void GradientNoise::operator()(std::span<const Vec3> points, std::span<double> out) const noexcept {
    // A cell met again gives the same gradients, whichever point met it.
    NoiseCells cells;
    for (std::size_t start = 0; start < points.size(); start += NoiseCells::kLanes) {
        noise_lanes(seed_, points.data() + start, std::min(NoiseCells::kLanes, points.size() - start), cells,
                    out.data() + start);
    }
}

void GradientNoise::operator()(std::span<const Vec3> points, NoiseCells& cells, std::span<double> out) const noexcept {
    noise_lanes(seed_, points.data(), std::min(NoiseCells::kLanes, points.size()), cells, out.data());
}

double GradientNoise::fbm(const Vec3& p, int octaves, double lacunarity, double gain) const noexcept {
    double sum = 0.0;
    const double norm = for_octaves(p, octaves, lacunarity, gain, [&](double amplitude, const Vec3& q) {
        sum += amplitude * Lattice(q).noise(seed_);
    });
    return norm > 0.0 ? sum / norm : 0.0;
}

Vec3 fbm3(const GradientNoise& x, const GradientNoise& y, const GradientNoise& z, const Vec3& p, int octaves,
          double lacunarity, double gain) noexcept {
    Vec3 sum;
    const double norm = for_octaves(p, octaves, lacunarity, gain, [&](double amplitude, const Vec3& q) {
        const Lattice at(q);
        sum += Vec3{at.noise(x.seed_), at.noise(y.seed_), at.noise(z.seed_)} * amplitude;
    });
    return norm > 0.0 ? sum / norm : Vec3{};
}

}  // namespace sphorex::terrain
