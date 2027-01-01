// Tests of the tones of the cells (cell_tones.hpp).
#include "scene/cell_tones.hpp"
#include "test_framework.hpp"
#include "ui/material_colors.hpp"

#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

TEST_CASE(cell_grid_tells_the_cells_of_a_chunk_apart) {
    // Fine cells and the default ones, and a level of detail over them; the last
    // place, where the halves of the chunk are not alike.
    for (const int depth : {45, 49}) {
        const DeepBall ball({.radius = 6.371e6, .depth = depth});
        for (const int level : {0, 2}) {
            for (const Vec3& towards : {Vec3{0.3, -0.5, 0.8}, Vec3{0.9, 0.2, 0.1}, Vec3{-0.58, 0.57, -0.58}}) {
                const ChunkCell cell = ball.cell_of(*ball.locate(towards.normalized() * 6.370e6), level);
                const ChunkGeometry g = ball.geometry(cell.key);
                const CellGrid grid = cell_grid(g.key, g.origin);
                const double top = g.r_outer();
                std::set<std::pair<int, int>> columns;
                double off = 0.0, out = 0.0;
                for (const SphericalQuad& column : g.columns) {
                    const auto [x, y] = grid.column(g.local(column.middle(), top));
                    columns.emplace(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)));
                    for (const Vec3& corner : column.at) {
                        for (const double v : grid.column(g.local(corner, top))) {
                            off = std::max(off, std::abs(v - std::round(v)));
                            out = std::max(out, std::abs(v));
                        }
                    }
                }
                CHECK(columns.size() == g.columns.size());
                CHECK(off < 0.01);  // their corners are whole numbers
                CHECK(out < 32.01);
            }
        }
    }
}

TEST_CASE(cell_grid_goes_on_from_a_chunk_to_the_one_over_it) {
    const DeepBall ball({.radius = 6.371e6, .depth = 45});
    ChunkKey key = ball.cell_of(*ball.locate(Vec3{0.3, -0.5, 0.8}.normalized() * 6.370e6), 0).key;
    const CellGrid under = cell_grid(key, ball.geometry(key).origin);
    ++key.group;
    const CellGrid over = cell_grid(key, ball.geometry(key).origin);
    CHECK(under.seed == over.seed);
    CHECK(over.layer == std::fmod(under.layer + static_cast<float>(kChunkLayers), static_cast<float>(kLayersWrap)));
    ++key.path;
    CHECK(cell_grid(key, ball.geometry(key).origin).seed != over.seed);
}

TEST_CASE(tones_of_every_material_are_its_colour_on_average) {
    Theme theme = default_theme();
    theme.materials[2].tones = {{0.2f, 0.4f, 0.0f}, {0.6f, 0.4f, 0.0f}, {0.1f, 0.1f, 0.0f}};
    for (std::size_t m = 0; m < theme.materials.size(); ++m) {
        const MaterialTones tones = material_tones(theme, m);
        for (std::size_t c = 0; c < 3; ++c) {
            double sum = 0.0;
            for (const auto& tint : tones.tints) {
                CHECK(tint[c] >= 0.0f);
                sum += tint[c];
            }
            CHECK_NEAR(sum / static_cast<double>(kToneRows), 1.0, 1e-5);
            CHECK(std::abs(tones.patch[c]) < 1.0f);
        }
    }
    CHECK_NEAR(material_tones(theme, 2).tints[1][0], 2.0, 1e-5);
    CHECK(material_tones(theme, 2).tints[1][2] == 1.0f);  // none of a colour has no mean to be over
    const MaterialTones grass = material_tones(theme, static_cast<std::size_t>(terrain::DeepMaterial::Grass));
    CHECK(grass.tints[0] != grass.tints[1] && grass.patch[0] > 0.0f);

    theme.light.tones = theme.light.patches = 0.0;
    const MaterialTones plain = material_tones(theme, 2);
    CHECK(plain.tints[0][0] == 1.0f && plain.tints[1][0] == 1.0f && plain.patch[0] == 0.0f);
}

TEST_CASE(tones_are_where_the_shader_looks_for_them) {
    const Theme theme = default_theme({{.name = "red lava", .color = {0.9f, 0.2f, 0.1f}, .texture = Pattern::Foliage}});
    const std::vector<Vector3> tones = tone_colors(theme);
    CHECK(tones.size() == (kToneRows + 1) * kShaderColors);
    const std::size_t own = color_index(terrain::own_material(0));
    CHECK(tones[own].x == material_tones(theme, terrain::kDeepMaterialCount).tints[0][0] && tones[own].x != 1.0f);
    CHECK(tones[color_index(terrain::own_material(1))].x == 1.0f);  // without a look
    CHECK(tones[kToneRows * kShaderColors + color_index(terrain::own_material(1))].x == 0.0f);
}

TEST_CASE(textures_are_fainter_in_finer_cells) {
    CHECK(texture_share(0.9) == 1.0 && texture_share(50.0) == 1.0);
    CHECK(texture_share(0.45) < 0.8 && texture_share(0.225) < texture_share(0.45));
    CHECK(texture_share(0.01) > 0.3);
    CHECK(tone_share(0.2) == 1.0 && tone_share(0.45) < 1.0 && tone_share(0.9) < tone_share(0.45));
    CHECK(tone_share(100.0) > 0.3);
}

TEST_CASE(patches_are_smooth_and_even_on_average) {
    const std::vector<std::uint8_t> texels = patch_texels();
    constexpr auto n = static_cast<std::size_t>(kPatchTexels);
    CHECK(texels.size() == n * n * n);
    double sum = 0.0;
    int step = 0, least = 255, most = 0;
    for (std::size_t i = 0; i < texels.size(); ++i) {
        sum += texels[i];
        least = std::min(least, int{texels[i]});
        most = std::max(most, int{texels[i]});
        // To the next along x, round to the first: without a seam.
        const std::size_t next = i % n == n - 1 ? i + 1 - n : i + 1;
        step = std::max(step, std::abs(int{texels[i]} - int{texels[next]}));
    }
    CHECK_NEAR(sum / static_cast<double>(texels.size()), 127.5, 0.5);
    CHECK(least < 50 && most > 205);
    CHECK(step < 130);
    CHECK(texels == patch_texels());
}
