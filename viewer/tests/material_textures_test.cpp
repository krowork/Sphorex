// Tests of the materials' textures (material_textures.hpp).
#include "scene/material_textures.hpp"
#include "scene/theme.hpp"
#include "test_framework.hpp"

#include <sphorex/terrain/deep_terrain.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace sphorex::viewer;

namespace {
constexpr std::size_t kSize = kTextureSize;
}

TEST_CASE(material_textures_keep_the_colour_of_their_material) {
    const OwnLooks own{{.name = "lava", .texture = Pattern::Strata}, {.name = "basalt", .texture = Pattern::Cracks}};
    // With two of one's own, after the library's, and the last, smooth.
    const auto textures = make_material_textures(default_theme(own).textures());
    constexpr std::size_t kLibrary = sphorex::terrain::kDeepMaterialCount * kSize * kSize * 4;
    CHECK(textures.size() == (sphorex::terrain::kDeepMaterialCount + 3) * kSize * kSize * 4);
    const auto without = make_material_textures(default_theme().textures());
    CHECK(without.size() == kLibrary + kSize * kSize * 4);
    CHECK(std::equal(without.begin(), without.begin() + kLibrary, textures.begin()));
    for (std::size_t m = 0; m < sphorex::terrain::kDeepMaterialCount + 3; ++m) {
        for (std::size_t c = 0; c < 3; ++c) {
            double sum = 0.0;
            for (std::size_t i = 0; i < kSize * kSize; ++i) sum += textures[(m * kSize * kSize + i) * 4 + c];
            CHECK_NEAR(sum / (kSize * kSize) / kTextureOne, 1.0, 0.01);
        }
    }
}

TEST_CASE(material_textures_repeat_without_a_seam) {
    // From the last column to the first, and the last row to the first, they
    // change as much as between any two next to each other.
    const auto textures = make_material_textures(default_theme().textures());
    for (std::size_t m = 0; m < sphorex::terrain::kDeepMaterialCount; ++m) {
        const auto at = [&](std::size_t x, std::size_t y) {
            return static_cast<int>(textures[((m * kSize + y) * kSize + x) * 4 + 1]);
        };
        double across = 0.0, down = 0.0, across_seam = 0.0, down_seam = 0.0;
        for (std::size_t a = 0; a < kSize; ++a) {
            for (std::size_t b = 0; b + 1 < kSize; ++b) {
                across += std::abs(at(b, a) - at(b + 1, a));
                down += std::abs(at(a, b) - at(a, b + 1));
            }
            across_seam += std::abs(at(kSize - 1, a) - at(0, a));
            down_seam += std::abs(at(a, kSize - 1) - at(a, 0));
        }
        CHECK(across_seam < 2.0 * across / (kSize - 1) + kSize);
        CHECK(down_seam < 2.0 * down / (kSize - 1) + kSize);
    }
}

TEST_CASE(waves_drift_each_its_own_way_and_wrap) {
    const WaveDrift start = wave_drift(0.0);
    for (std::size_t i = 0; i < kWavesM.size(); ++i) CHECK(start.along[i] == 0.0 && start.across[i] == 0.0);
    // After days on end too, a frame moves them as little as at the start.
    for (const double t : {0.0, 1.0e6}) {
        const WaveDrift before = wave_drift(t), after = wave_drift(t + 0.02);
        for (std::size_t i = 0; i < kWavesM.size(); ++i) {
            CHECK(before.along[i] >= 0.0 && before.along[i] < 1.0);
            CHECK(before.across[i] >= 0.0 && before.across[i] < 1.0);
            CHECK(before.phase[i] >= 0.0 && before.phase[i] < 1.0);
            CHECK_NEAR(std::remainder(after.phase[i] - before.phase[i], 1.0) * kRiverS[i], 0.02, 1e-6);
            // The shortest way round.
            const double along = std::remainder(after.along[i] - before.along[i], 1.0) * kWavesM[i];
            const double across = std::remainder(after.across[i] - before.across[i], 1.0) * kWavesM[i];
            CHECK(along > 0.0);  // down the falls
            CHECK(std::hypot(along, across) > 0.005 && std::hypot(along, across) < 0.1);
        }
    }
}

TEST_CASE(material_textures_have_holes_between_the_leaves_alone) {
    namespace terrain = sphorex::terrain;
    const OwnLooks own{{.name = "cap", .texture = Pattern::Foliage}};
    const auto sources = default_theme(own).textures();
    const auto textures = make_material_textures(sources);
    for (std::size_t m = 0; m <= sources.size(); ++m) {
        double solid = 0.0, holes = 0.0;
        for (std::size_t i = 0; i < kSize * kSize; ++i) {
            const int a = textures[(m * kSize * kSize + i) * 4 + 3];
            solid += a / 255.0;
            holes += a < 128 ? 1.0 : 0.0;
        }
        solid /= kSize * kSize;
        holes /= kSize * kSize;
        if (m < terrain::kDeepMaterialCount && terrain::is_foliage(static_cast<terrain::DeepMaterial>(m))) {
            CHECK(holes > 0.1 && holes < 0.45);
            CHECK(solid > 0.53);  // closed in the smallest mipmap
        } else {
            CHECK(holes == 0.0 && solid == 1.0);  // one's own too
        }
    }
    // A picture is whole.
    const auto picture = std::make_shared<const Texels>(kTextureBytes, std::uint8_t{90});
    const TextureSource leaves{.picture = picture, .foliage = true};
    const auto drawn = make_material_textures(std::span(&leaves, 1));
    CHECK(drawn[3] == 255 && drawn[kTextureBytes - 1] == 255);
}
