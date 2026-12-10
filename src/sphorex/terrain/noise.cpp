#include "sphorex/terrain/noise.hpp"

#include <cmath>

namespace sphorex::terrain {

namespace {

double fade(double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }

double lerp(double a, double b, double t) { return a + t * (b - a); }

/// Dot product of the offset (x, y, z) with one of Perlin's 12 edge gradients
/// (4 of them repeated to make 16 entries).
double gradient(std::uint64_t hash, double x, double y, double z) {
    switch (hash & 15u) {
        case 0: return x + y;
        case 1: return -x + y;
        case 2: return x - y;
        case 3: return -x - y;
        case 4: return x + z;
        case 5: return -x + z;
        case 6: return x - z;
        case 7: return -x - z;
        case 8: return y + z;
        case 9: return -y + z;
        case 10: return y - z;
        case 11: return -y - z;
        case 12: return x + y;
        case 13: return -y + z;
        case 14: return -x + y;
        default: return -y - z;
    }
}

}  // namespace

double GradientNoise::operator()(const Vec3& p) const noexcept {
    const double fx = std::floor(p.x);
    const double fy = std::floor(p.y);
    const double fz = std::floor(p.z);
    const auto ix = static_cast<std::int64_t>(fx);
    const auto iy = static_cast<std::int64_t>(fy);
    const auto iz = static_cast<std::int64_t>(fz);
    const double x = p.x - fx;
    const double y = p.y - fy;
    const double z = p.z - fz;

    auto hash = [&](std::int64_t dx, std::int64_t dy, std::int64_t dz) {
        const auto hx = static_cast<std::uint64_t>(ix + dx) * 0x9E3779B97F4A7C15ull;
        const auto hy = static_cast<std::uint64_t>(iy + dy) * 0xC2B2AE3D27D4EB4Full;
        const auto hz = static_cast<std::uint64_t>(iz + dz) * 0x165667B19E3779F9ull;
        return mix64(seed_ ^ hx ^ mix64(hy ^ mix64(hz)));
    };

    const double u = fade(x);
    const double v = fade(y);
    const double w = fade(z);
    const double x00 = lerp(gradient(hash(0, 0, 0), x, y, z), gradient(hash(1, 0, 0), x - 1, y, z), u);
    const double x10 = lerp(gradient(hash(0, 1, 0), x, y - 1, z), gradient(hash(1, 1, 0), x - 1, y - 1, z), u);
    const double x01 = lerp(gradient(hash(0, 0, 1), x, y, z - 1), gradient(hash(1, 0, 1), x - 1, y, z - 1), u);
    const double x11 =
        lerp(gradient(hash(0, 1, 1), x, y - 1, z - 1), gradient(hash(1, 1, 1), x - 1, y - 1, z - 1), u);
    return lerp(lerp(x00, x10, v), lerp(x01, x11, v), w);
}

double GradientNoise::fbm(const Vec3& p, int octaves, double lacunarity, double gain) const noexcept {
    double sum = 0.0;
    double norm = 0.0;
    double amplitude = 1.0;
    double frequency = 1.0;
    for (int o = 0; o < octaves; ++o) {
        // A fixed per-octave offset decorrelates the octaves at the origin.
        const double shift = 17.31 * static_cast<double>(o);
        sum += amplitude * (*this)(p * frequency + Vec3{shift, -shift, 0.5 * shift});
        norm += amplitude;
        amplitude *= gain;
        frequency *= lacunarity;
    }
    return norm > 0.0 ? sum / norm : 0.0;
}

}  // namespace sphorex::terrain
