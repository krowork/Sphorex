#include "scene/material_textures.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace sphorex::viewer {

namespace {

constexpr double kTau = 2.0 * std::numbers::pi;

/// In [0, 1), of a point of a lattice.
double random_at(int x, int y, std::uint32_t seed) {
    std::uint32_t h = seed * 0x9E3779B1u ^ static_cast<std::uint32_t>(x) * 0x85EBCA77u ^
                      static_cast<std::uint32_t>(y) * 0xC2B2AE3Du;
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    return static_cast<double>(h ^ (h >> 15)) / 4294967296.0;
}

/// Smooth noise in [0, 1] at (u, v) of a texture 1 across, on a lattice of
/// nx × ny points that repeats with it.
double noise(double u, double v, int nx, int ny, std::uint32_t seed) {
    const double x = u * nx, y = v * ny;
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    const auto smooth = [](double t) { return t * t * (3.0 - 2.0 * t); };
    const double fx = smooth(x - x0), fy = smooth(y - y0);
    const auto at = [&](int i, int j) {
        return random_at(((x0 + i) % nx + nx) % nx, ((y0 + j) % ny + ny) % ny, seed);
    };
    return std::lerp(std::lerp(at(0, 0), at(1, 0), fx), std::lerp(at(0, 1), at(1, 1), fx), fy);
}

/// Octaves of noise, each twice as fine and half as strong, in [0, 1].
double octaves(double u, double v, int nx, int ny, int count, std::uint32_t seed) {
    double sum = 0.0, weight = 0.0, share = 1.0;
    for (int i = 0; i < count; ++i, nx *= 2, ny *= 2, share *= 0.5) {
        sum += share * noise(u, v, nx, ny, seed + static_cast<std::uint32_t>(i));
        weight += share;
    }
    return sum / weight;
}

/// Points scattered one to a square of an n × n lattice that repeats: how far
/// the nearest is and the next (in squares), and a number in [0, 1) of the
/// nearest.
struct Near {
    double first = 9.0, second = 9.0, id = 0.0;
};
Near nearest(double u, double v, int n, std::uint32_t seed) {
    const double x = u * n, y = v * n;
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    Near near;
    for (int j = y0 - 1; j <= y0 + 1; ++j) {
        for (int i = x0 - 1; i <= x0 + 1; ++i) {
            const int wi = (i % n + n) % n, wj = (j % n + n) % n;
            const double d = std::hypot(i + random_at(wi, wj, seed) - x, j + random_at(wi, wj, seed + 1) - y);
            if (d < near.first) {
                near = {d, near.first, random_at(wi, wj, seed + 2)};
            } else {
                near.second = std::min(near.second, d);
            }
        }
    }
    return near;
}

/// How light a pattern is at a point, about 1; make_material_textures() puts
/// its mean at 1.
double light_at(Pattern pattern, double u, double v, std::uint32_t seed) {
    const auto fine = [&](int n) { return noise(u, v, n, n, seed + 40) - 0.5; };
    switch (pattern) {
        case Pattern::Rough: {
            const double crack = std::abs(octaves(u, v, 5, 5, 4, seed + 10) - 0.5);
            return 0.65 + 0.6 * octaves(u, v, 4, 4, 6, seed) + 0.25 * std::min(1.0, crack / 0.05);
        }
        case Pattern::Grains: {
            const Near stones = nearest(u, v, 24, seed + 10);
            const double stone = stones.id > 0.7 ? 0.35 * std::max(0.0, 1.0 - stones.first / 0.35) : 0.0;
            return 0.6 + 0.8 * octaves(u, v, 8, 8, 5, seed) + stone;
        }
        case Pattern::Ripples: {
            const double bend = 1.2 * octaves(u, v, 3, 3, 3, seed);
            return 1.0 + 0.09 * std::sin(kTau * (9.0 * v + bend)) + 0.22 * fine(128);
        }
        case Pattern::Blades: {
            // Strokes long one way, of two leanings, over dark gaps.
            const double lean = 0.5 * noise(u, v, 4, 4, seed + 20);
            const double a = noise(u + lean / 8.0, v, 96, 12, seed);
            const double b = noise(u, v + lean / 8.0, 80, 16, seed + 5);
            return 0.45 + 0.8 * std::max(a, b) * std::max(a, b) + 0.35 * octaves(u, v, 6, 6, 3, seed + 10);
        }
        case Pattern::Litter: {
            // Leaves of two sizes, their outlines bent, without dark edges
            // that would make tiles of them.
            const double bu = u + 0.03 * octaves(u, v, 16, 16, 3, seed + 20);
            const double bv = v + 0.03 * octaves(u, v, 16, 16, 3, seed + 25);
            const double leaves = 0.6 * nearest(bu, bv, 48, seed).id + 0.4 * nearest(bu, bv, 29, seed + 5).id;
            return 0.55 + 0.35 * leaves + 0.6 * octaves(u, v, 6, 6, 6, seed + 10);
        }
        case Pattern::Smooth: return 0.94 + 0.1 * octaves(u, v, 4, 4, 3, seed) + 0.06 * fine(128);
        case Pattern::Cracks: {
            const Near plate = nearest(u + 0.06 * octaves(u, v, 5, 5, 3, seed + 10), v, 4, seed);
            const double crack = std::min(1.0, (plate.second - plate.first) / 0.05);
            return 0.8 + 0.15 * crack + 0.12 * octaves(u, v, 4, 4, 4, seed + 20);
        }
        case Pattern::Fibres: {
            const double furrow = noise(u + 0.03 * noise(u, v, 4, 4, seed + 10), v, 28, 5, seed);
            return 0.5 + 0.7 * furrow + 0.35 * octaves(u, v, 16, 16, 4, seed + 20);
        }
        case Pattern::Foliage: {
            const Near leaf = nearest(u, v, 18, seed);
            return 0.6 + 0.45 * leaf.id + 0.5 * std::max(0.0, 1.0 - leaf.first) * (0.6 + 0.8 * noise(u, v, 5, 5, seed + 10));
        }
        case Pattern::Strata: {
            const double y = v + 0.05 * octaves(u, v, 3, 3, 3, seed + 10);
            return 0.7 + 0.35 * noise(0.0, y, 1, 14, seed) + 0.35 * octaves(u, v, 8, 8, 5, seed + 20);
        }
        case Pattern::Waves: {
            // Two trains of crests, longer than they are wide and bent, sharp
            // on top and flat between them.
            const double bu = u + 0.10 * octaves(u, v, 4, 4, 3, seed + 20);
            const double bv = v + 0.10 * octaves(u, v, 4, 4, 3, seed + 25);
            const auto crest = [](double height) { return 1.0 - std::min(1.0, std::abs(height - 0.5) / 0.28); };
            const double large = crest(noise(bu, bv, 5, 9, seed));
            const double small = crest(noise(bu, bv, 13, 21, seed + 5));
            return 0.75 + 0.35 * large * large + 0.25 * small * small + 0.15 * octaves(u, v, 6, 6, 3, seed + 10);
        }
    }
    return 1.0;
}

/// How solid the leaves are at a point: 0.5 on their outlines, less in the
/// holes. Each is pointed at both ends and lies its own way, on the lighter
/// spots of Pattern::Foliage (its lattice and seed); here and there they are
/// thinner, and leave larger holes.
double leaves_at(double u, double v, std::uint32_t seed) {
    constexpr int n = 18;
    constexpr double kHalfLength = 0.95, kHalfWidth = 0.38;  // in squares of the lattice
    const double x = u * n, y = v * n;
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    double inside = -1.0;
    for (int j = y0 - 1; j <= y0 + 1; ++j) {
        for (int i = x0 - 1; i <= x0 + 1; ++i) {
            const int wi = (i % n + n) % n, wj = (j % n + n) % n;
            const double dx = x - i - random_at(wi, wj, seed), dy = y - j - random_at(wi, wj, seed + 1);
            const double lie = kTau * random_at(wi, wj, seed + 3);
            const double along = (dx * std::cos(lie) + dy * std::sin(lie)) / kHalfLength;
            const double across = std::abs(dy * std::cos(lie) - dx * std::sin(lie));
            inside = std::max(inside, kHalfWidth * (1.0 - along * along) - across);
        }
    }
    const double thinner = 0.3 * std::max(0.0, noise(u, v, 7, 7, seed + 70) - 0.35);
    return 0.5 + 4.0 * (inside - thinner);
}

/// As leaves_at(), of needles: upright strokes, in tufts.
double needles_at(double u, double v, std::uint32_t seed) {
    return 0.5 + 2.2 * (0.6 * noise(u, v, 64, 14, seed + 71) + 0.4 * noise(u, v, 12, 9, seed + 70) - 0.4);
}

/// The texels of a pattern, 1 on average, made with this seed; with holes if
/// it is of leaves.
void write_pattern(Pattern pattern, bool foliage, std::uint32_t seed, std::span<std::uint8_t> out) {
    constexpr auto kSize = static_cast<std::size_t>(kTextureSize);
    constexpr std::size_t kTexels = kSize * kSize;
    std::vector<double> light(kTexels);
    double sum = 0.0;
    for (std::size_t i = 0; i < kTexels; ++i) {
        const double u = (static_cast<double>(i % kSize) + 0.5) / kTextureSize;
        const double v = (static_cast<double>(i / kSize) + 0.5) / kTextureSize;
        light[i] = light_at(pattern, u, v, seed);
        if (foliage && (pattern == Pattern::Foliage || pattern == Pattern::Blades)) {
            const double solid = pattern == Pattern::Foliage ? leaves_at(u, v, seed) : needles_at(u, v, seed);
            out[i * 4 + 3] = static_cast<std::uint8_t>(std::clamp(255.0 * solid + 0.5, 0.0, 255.0));
        }
        sum += light[i];
    }
    const double mean = sum / static_cast<double>(kTexels);
    for (std::size_t i = 0; i < kTexels; ++i) {
        const double value = light[i] / mean;
        // What is lighter is a little warmer too, and what is darker, colder.
        const std::array<double, 3> warmth{0.12, 0.0, -0.12};
        for (std::size_t c = 0; c < 3; ++c) {
            const double byte = kTextureOne * (value + warmth[c] * (value - 1.0));
            out[i * 4 + c] = static_cast<std::uint8_t>(std::clamp(byte + 0.5, 0.0, 255.0));
        }
    }
}

/// Those of a picture, each of its colours over its mean.
void write_picture(const Texels& picture, std::span<std::uint8_t> out) {
    for (std::size_t c = 0; c < 3; ++c) {
        double sum = 0.0;
        for (std::size_t i = c; i < picture.size(); i += 4) sum += picture[i];
        const double mean = sum / static_cast<double>(picture.size() / 4);
        for (std::size_t i = c; i < picture.size(); i += 4) {
            const double byte = mean > 0.0 ? kTextureOne * picture[i] / mean : kTextureOne;
            out[i] = static_cast<std::uint8_t>(std::clamp(byte + 0.5, 0.0, 255.0));
        }
    }
}

}  // namespace

Texels make_material_textures(std::span<const TextureSource> sources) {
    Texels out((sources.size() + 1) * kTextureBytes, 255);
    for (std::size_t m = 0; m <= sources.size(); ++m) {
        const auto texture = std::span(out).subspan(m * kTextureBytes, kTextureBytes);
        const TextureSource source = m < sources.size() ? sources[m] : TextureSource{};
        if (source.picture) write_picture(*source.picture, texture);
        else write_pattern(source.pattern, source.foliage, static_cast<std::uint32_t>(1000 * (m + 1)), texture);
    }
    return out;
}

WaveDrift wave_drift(double seconds) {
    // Metres a second. Along, all the same way: down the falls (deep.frag).
    constexpr std::array<double, 3> kAlong{0.35, 0.7, 2.4}, kAcross{0.25, -0.9, 1.5};
    const auto wrap = [](double textures) { return std::min(textures - std::floor(textures), 1.0 - 1e-9); };
    WaveDrift drift;
    for (std::size_t i = 0; i < kWavesM.size(); ++i) {
        drift.along[i] = wrap(kAlong[i] * seconds / kWavesM[i]);
        drift.across[i] = wrap(kAcross[i] * seconds / kWavesM[i]);
        drift.phase[i] = wrap(seconds / kRiverS[i]);
    }
    return drift;
}

}  // namespace sphorex::viewer
