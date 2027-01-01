#include "scene/cell_tones.hpp"

#include <sphorex/quad_grid.hpp>
#include <sphorex/terrain/deep_material.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <random>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

using Color = std::array<float, 3>;

/// The tones that go with a texture, over any scale, and its patches.
struct Natural {
    std::vector<Color> tones;
    Color patch;
};
Natural natural_tones(Pattern pattern, bool foliage) {
    switch (pattern) {
        case Pattern::Foliage:
        case Pattern::Blades:
            // Darker, yellower, bluer and a touch of brown.
            if (foliage) {
                return {{{0.78f, 0.84f, 0.80f}, {1.14f, 1.12f, 0.92f}, {0.88f, 1.02f, 1.22f}, {1.20f, 1.02f, 0.92f}},
                        {0.08f, 0.03f, 0.00f}};
            }
            return {{{0.86f, 0.91f, 0.88f}, {1.09f, 1.07f, 0.94f}, {0.94f, 1.02f, 1.05f}, {1.12f, 1.01f, 0.96f}},
                    {0.22f, 0.07f, 0.03f}};
        case Pattern::Litter:
            return {{{0.80f, 0.86f, 0.84f}, {1.10f, 1.10f, 0.92f}, {0.86f, 1.02f, 1.06f}, {1.30f, 1.04f, 0.96f}},
                    {0.18f, 0.05f, 0.03f}};
        case Pattern::Fibres:
            return {{{0.84f, 0.84f, 0.86f}, {1.12f, 1.10f, 1.06f}, {1.04f, 0.98f, 0.92f}}, {0.05f, 0.05f, 0.05f}};
        case Pattern::Grains:
            return {{{0.88f, 0.87f, 0.86f}, {1.08f, 1.05f, 1.00f}, {1.06f, 1.00f, 0.94f}, {0.96f, 0.98f, 1.02f}},
                    {0.10f, 0.09f, 0.08f}};
        case Pattern::Rough:
        case Pattern::Strata:
            return {{{0.88f, 0.89f, 0.92f}, {1.08f, 1.07f, 1.05f}, {1.05f, 1.00f, 0.94f}, {0.97f, 1.00f, 1.00f}},
                    {0.10f, 0.08f, 0.06f}};
        case Pattern::Ripples:
            return {{{0.96f, 0.95f, 0.93f}, {1.03f, 1.03f, 1.03f}, {1.02f, 1.00f, 0.97f}}, {0.05f, 0.05f, 0.06f}};
        case Pattern::Cracks:
            return {{{0.95f, 0.96f, 0.98f}, {1.03f, 1.03f, 1.02f}, {1.00f, 1.00f, 1.00f}}, {0.03f, 0.03f, 0.02f}};
        case Pattern::Smooth:
            return {{{0.985f, 0.985f, 0.99f}, {1.01f, 1.01f, 1.01f}}, {0.01f, 0.01f, 0.01f}};
        case Pattern::Waves: break;
    }
    return {{{1.0f, 1.0f, 1.0f}}, {0.0f, 0.0f, 0.0f}};
}

bool is_foliage(std::size_t material) {
    return material < terrain::kDeepMaterialCount && terrain::is_foliage(static_cast<terrain::DeepMaterial>(material));
}

}  // namespace

CellGrid cell_grid(const ChunkKey& key, const Vec3& origin) {
    const SphericalQuad quad = path_quad(key.base, key.quad_depth(), key.path);
    const Vec3 up = quad.middle();
    // Its corners from the apex of its first half on, from its middle.
    std::array<Vec3, 4> at;
    for (std::size_t k = 0; k < 4; ++k) at[k] = quad.at[(quad.apex + k) % 4] - up;
    const double columns = std::ldexp(1.0, (key.cell_depth() - key.quad_depth()) / 2);
    Vec3 x = at[1] - at[0], y = at[3] - at[0];
    // The first half's are even, and so are those of the other, on from it: as
    // many as `fold` more of one and less of the other where the quad is no parallelogram.
    const auto gradient = [&](const Vec3& along, const Vec3& across) {
        const Vec3 over = cross(across, up);
        return over * (columns / dot(along, over));
    };
    CellGrid out;
    out.across = gradient(x, y);
    out.along = gradient(y, x);
    const Vec3 edge = cross(at[3] - at[1], up);
    double missing = columns - dot(out.across, at[2] - at[0]);
    if (missing < 0.0) {  // the names of the two are all the same
        std::swap(out.across, out.along);
        missing = -missing;
    }
    out.fold = edge * (missing / dot(edge, at[2] - at[1]));
    out.off = 0.5 * (dot(out.along, at[0]) - dot(out.across, at[0]));
    const double per_metre = 1.0 / origin.length();
    out.across *= per_metre;
    out.along *= per_metre;
    out.fold *= per_metre;
    std::uint64_t mixed = (key.path * 31 + key.base) * 31 + key.level;
    mixed = (mixed ^ (mixed >> 31)) * 0x9E3779B97F4A7C15u;
    out.seed = static_cast<float>(mixed >> 44);  // 20 bits: whole in a float
    out.layer = static_cast<float>(std::uint64_t{key.group} * kChunkLayers % kLayersWrap);
    return out;
}

std::array<double, 2> CellGrid::column(const Vec3& place) const {
    const double folded = std::max(dot(fold, place), 0.0) + off;
    return {dot(across, place) + folded, dot(along, place) - folded};
}

double tone_share(double cell_m) {
    constexpr double kFineM = 0.25, kCoarseM = 0.9, kLeast = 0.35;
    const double t = std::clamp((cell_m - kFineM) / (kCoarseM - kFineM), 0.0, 1.0);
    return 1.0 + (kLeast - 1.0) * t;
}

MaterialTones material_tones(const Theme& theme, std::size_t material) {
    const ThemeMaterial& its = theme.materials.at(material);
    Natural natural = natural_tones(its.texture.pattern, is_foliage(material));
    if (!its.tones.empty()) natural.tones = its.tones;
    Color mean{};
    for (const Color& tone : natural.tones) {
        for (std::size_t c = 0; c < 3; ++c) mean[c] += tone[c] / static_cast<float>(natural.tones.size());
    }
    const auto strength = static_cast<float>(theme.light.tones);
    MaterialTones out;
    for (std::size_t row = 0; row < kToneRows; ++row) {
        const Color& tone = natural.tones[row % natural.tones.size()];
        for (std::size_t c = 0; c < 3; ++c) {
            out.tints[row][c] = mean[c] > 0.0f ? 1.0f + strength * (tone[c] / mean[c] - 1.0f) : 1.0f;
        }
    }
    for (std::size_t c = 0; c < 3; ++c) out.patch[c] = static_cast<float>(theme.light.patches) * natural.patch[c];
    return out;
}

std::vector<std::uint8_t> patch_texels() {
    // Two sizes of smooth noise, of 4 texels and of 2, each between its own corners.
    constexpr auto kSize = static_cast<std::size_t>(kPatchTexels);
    std::vector<double> sum(kSize * kSize * kSize, 0.0);
    std::mt19937 random(1);
    for (const auto& [step, weight] : {std::pair{std::size_t{4}, 0.65}, std::pair{std::size_t{2}, 0.35}}) {
        const std::size_t corners = kSize / step;
        std::vector<double> at(corners * corners * corners);
        for (double& v : at) v = static_cast<double>(random()) / 4294967295.0 * 2.0 - 1.0;
        const auto corner = [&](std::size_t x, std::size_t y, std::size_t z) {
            return at[((z % corners) * corners + y % corners) * corners + x % corners];
        };
        const auto part = [step](std::size_t i) {
            const double t = static_cast<double>(i % step) / static_cast<double>(step);
            return t * t * (3.0 - 2.0 * t);
        };
        for (std::size_t i = 0; i < sum.size(); ++i) {
            const std::size_t x = i % kSize, y = i / kSize % kSize, z = i / (kSize * kSize);
            const auto row = [&](std::size_t dy, std::size_t dz) {
                return std::lerp(corner(x / step, y / step + dy, z / step + dz),
                                 corner(x / step + 1, y / step + dy, z / step + dz), part(x));
            };
            sum[i] += weight * std::lerp(std::lerp(row(0, 0), row(1, 0), part(y)),
                                         std::lerp(row(0, 1), row(1, 1), part(y)), part(z));
        }
    }
    const double mean = std::accumulate(sum.begin(), sum.end(), 0.0) / static_cast<double>(sum.size());
    std::vector<std::uint8_t> out(sum.size());
    std::ranges::transform(sum, out.begin(), [mean](double v) {
        return static_cast<std::uint8_t>(std::lround(std::clamp(127.5 * (1.0 + v - mean), 0.0, 255.0)));
    });
    return out;
}

double texture_share(double cell_m) {
    constexpr double kFineM = 0.1, kCoarseM = 0.8, kLeast = 0.35;
    const double t = std::clamp((cell_m - kFineM) / (kCoarseM - kFineM), 0.0, 1.0);
    return kLeast + (1.0 - kLeast) * t;
}

}  // namespace sphorex::viewer
