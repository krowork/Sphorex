// Tests of what a program's own planet brings to the viewer, with the
// extension of examples/viewer_mushrooms.cpp.
#include "scene/extension.hpp"
#include "test_framework.hpp"
#include "ui/material_colors.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <string>

using namespace sphorex;
using namespace sphorex::viewer;

TEST_CASE(extension_brings_its_pieces_and_the_look_of_its_materials) {
    const Extension& e = extension();
    CHECK(&e == &extension() && !e.parts.pieces.changes().empty());
    CHECK(e.materials.size() == 2);
    CHECK(material_name(terrain::own_material(1), e.materials) == "mushroom cap");
    CHECK(material_name(terrain::own_material(2), e.materials) == "own");
    CHECK(material_name(terrain::DeepMaterial::Rock, e.materials) == "rock");
}

TEST_CASE(extension_mushrooms_have_their_caps_on_top) {
    const DeepBall ball({.radius = 6.391e6, .depth = 45});
    const auto& pieces = extension().parts.pieces;
    const auto growths = pieces.growths(surface::Biome::TemperateForest, false);
    const auto mushroom = std::ranges::find_if(growths, [](const auto& g) { return procgen::is_own_piece(g.kind); });
    CHECK(mushroom != growths.end());
    const Vec3 foot = Vec3{0.3, -0.5, 0.8}.normalized() * 6.371e6;
    for (std::uint64_t seed = 0; seed < 20; ++seed) {
        Random random(seed);
        const auto cells = procgen::piece_cells(ball, pieces.piece(mushroom->kind).design(random, {}), foot, seed);
        int caps = 0, stalks = 0;
        for (const procgen::PieceCell& c : cells) {
            const double over = ball.boundary(c.id.shell) - foot.length();
            const bool cap = c.material == terrain::own_material(1);
            if (cap) CHECK(over > 3.0 && over < 13.0);
            ++(cap ? caps : stalks);
        }
        CHECK(caps > 20 && stalks > 20);
    }
}

TEST_CASE(extension_materials_have_colours_of_their_own_in_the_shader) {
    const auto same = [](const Vector3& a, const Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    const Theme theme = default_theme(extension().materials);
    const auto colors = shader_colors(theme);
    for (std::size_t m = 0; m < terrain::kDeepMaterialCount; ++m) {
        CHECK(color_index(static_cast<terrain::DeepMaterial>(m)) == m && same(colors[m], to_vector(theme.materials[m].color)));
    }
    const auto of = [&](std::size_t n) { return colors[color_index(terrain::own_material(n))]; };
    CHECK(of(0).x == 0.86f && of(1).x == 0.72f);
    for (std::size_t n = 2; n < terrain::kOwnMaterialCount; ++n) CHECK(same(of(n), kPlainColor));
    CHECK(color_index(terrain::own_material(kMostOwnLooks - 1)) + 1 == color_index(terrain::own_material(kMostOwnLooks)));
    CHECK(color_index(terrain::own_material(127)) == kShaderColors - 1);
    // The shader counts them alike.
    std::ifstream in(SPHOREX_SHADERS "/deep.frag");
    const std::string frag{std::istreambuf_iterator<char>(in), {}};
    CHECK(frag.find("materialColors[" + std::to_string(kShaderColors) + "]") != std::string::npos);
    CHECK(frag.find("kLibraryColors = " + std::to_string(kLibraryColors) + ";") != std::string::npos);
    CHECK(frag.find("+ kLibraryColors, " + std::to_string(kShaderColors - 1) + ")") != std::string::npos);
}
