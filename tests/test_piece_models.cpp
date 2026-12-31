// Tests of the models of the pieces (src/sphorex/procgen/piece_models.hpp): that
// what is copied from them is what their solids give, wherever and however turned.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include "../src/sphorex/procgen/piece_models.hpp"

#include <sphorex/procgen.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <random>
#include <tuple>
#include <vector>

using namespace sphorex;
using namespace sphorex::procgen;
using namespace sphorex::terrain;
using namespace sphorex_test;

namespace {

constexpr double kGround = 6'371'000.0;

/// Cells of 16 cm.
const DeepBall& fine() {
    static const DeepBall ball({.radius = kGround + 1000.0, .depth = 50});
    return ball;
}

const std::vector<PieceKind> kKinds{PieceKind::Oak,  PieceKind::GiantTree, PieceKind::Palm,       PieceKind::Spruce,
                                    PieceKind::Pine, PieceKind::Acacia,    PieceKind::JungleTree, PieceKind::Boulder,
                                    PieceKind::Bush, PieceKind::Hedge};

double volume(const DeepBall& ball, const std::vector<CoverCell>& cells, int level) {
    const double c = std::ldexp(ball.shell_thickness(), level);
    double n = 0.0;
    for (const CoverCell& cell : cells) n += cell.count;
    return n * c * c * c;
}

/// The share of the cells that hang, side by side, from those at the ground.
double held(const DeepBall& ball, const std::vector<CoverCell>& cells, int level, const Vec3& foot) {
    std::map<std::array<std::int64_t, 3>, std::vector<std::size_t>> at_corner;  // the columns there
    std::vector<std::size_t> column_of(cells.size());
    std::vector<std::vector<std::size_t>> columns;  // their runs
    std::vector<SphericalQuad> quads;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (i == 0 || cells[i].path != cells[i - 1].path || cells[i].base != cells[i - 1].base) {
            const int depth = ball.locate(foot)->depth - 2 * level;
            quads.push_back(path_quad(cells[i].base, depth, cells[i].path));
            for (const Vec3& c : quads.back().at) {
                at_corner[{std::llround(c.x * kGround * 1e3), std::llround(c.y * kGround * 1e3),
                           std::llround(c.z * kGround * 1e3)}]
                    .push_back(columns.size());
            }
            columns.emplace_back();
        }
        column_of[i] = columns.size() - 1;
        columns.back().push_back(i);
    }
    std::vector<std::map<std::size_t, int>> shared(columns.size());
    for (const auto& [corner, there] : at_corner) {
        for (const std::size_t a : there) {
            for (const std::size_t b : there) {
                if (a != b) ++shared[a][b];
            }
        }
    }
    const auto top = [&](std::size_t i) { return cells[i].shell + (std::uint32_t{cells[i].count} << level); };
    const std::uint32_t ground = ball.locate(foot)->shell;
    std::vector<char> in(cells.size(), 0);
    std::vector<std::size_t> todo;
    const auto reach = [&](std::size_t i) {
        if (in[i]) return;
        in[i] = 1;
        todo.push_back(i);
    };
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (cells[i].shell <= ground + (1u << level)) reach(i);
    }
    while (!todo.empty()) {
        const std::size_t i = todo.back();
        todo.pop_back();
        for (const std::size_t j : columns[column_of[i]]) {
            if (top(j) == cells[i].shell || top(i) == cells[j].shell) reach(j);
        }
        for (const auto& [other, corners] : shared[column_of[i]]) {
            if (corners < 2) continue;
            for (const std::size_t j : columns[other]) {
                if (cells[j].shell < top(i) && cells[i].shell < top(j)) reach(j);
            }
        }
    }
    double all = 0.0, some = 0.0;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        all += cells[i].count;
        some += in[i] ? cells[i].count : 0.0;
    }
    return some / all;
}

}  // namespace

TEST_CASE(piece_models_give_what_their_solids_do) {
    const DeepBall& ball = fine();
    const PieceCatalogue catalogue;
    const std::vector<Vec3> dirs = random_directions(3, 51);
    for (const PieceKind kind : kKinds) {
        const GroundPiece& of = catalogue.piece(kind);
        Random random(4);
        const PieceShape shape = piece_shape(of.aged ? of.aged(random, TreeAge::Mature, false) : of.design(random, 0.0), 4, true);
        const PieceModel model = piece_model(shape, ball.shell_thickness());
        double least = 1.0;
        for (std::size_t p = 0; p < dirs.size(); ++p) {
            const Vec3 foot = dirs[p] * kGround;
            const double turn = 0.9 + 2.0 * static_cast<double>(p);
            const auto direct = shape_cells(ball, shape, foot, turn, 0);
            const double size = volume(ball, direct, 0);
            for (const int level : {0, 1}) {
                const auto cells = model_cells(ball, model, foot, turn, level);
                CHECK(std::ranges::is_sorted(cells, {}, [](const CoverCell& c) { return std::tuple{c.base, c.path, c.shell}; }));
                CHECK(cells == model_cells(ball, model, foot, turn, level));
                const double ratio = volume(ball, cells, level) / size;
                CHECK(ratio > 0.9 && ratio < 1.1);
                // Only the finest are cut down: in coarser ones the fronds, as thin as a
                // cell, are broken lines.
                if (level == 0) least = std::min(least, held(ball, cells, level, foot));
            }
            // In the same place: most of the cells of one are the other's.
            std::map<std::tuple<int, std::uint64_t, std::uint32_t>, DeepMaterial> there;
            for (const CoverCell& c : direct) there[{c.base, c.path, c.shell}] = c.material;
            double same = 0.0;
            for (const CoverCell& c : model_cells(ball, model, foot, turn, 0)) {
                for (std::uint32_t i = 0; i < c.count; ++i) {
                    const auto found = there.find({c.base, c.path, c.shell + i});
                    same += found != there.end() && found->second == c.material ? 1.0 : 0.0;
                }
            }
            const double share = same / static_cast<double>(direct.size());
            if (share < 0.85) std::printf("    %s: %.3f alike\n", to_string(kind), share);
            CHECK(share > 0.7);
        }
        if (least < 0.998) std::printf("    %s: %.5f held\n", to_string(kind), least);
        CHECK(least > 0.998);
    }
}

TEST_CASE(piece_models_are_the_same_from_the_cache) {
    const std::filesystem::path folder =
        std::filesystem::temp_directory_path() / ("sphorex_pieces_" + std::to_string(std::random_device{}()));
    const DeepBall& ball = fine();
    PieceCatalogue catalogue;
    for (std::size_t b = 1; b < surface::kBiomeCount; ++b) {
        const auto biome = static_cast<surface::Biome>(b);
        if (biome != surface::Biome::Sea) catalogue.clear(biome);
    }
    catalogue.grow(surface::Biome::Taiga, {.kind = PieceKind::Spruce, .chance = 0.1});
    catalogue.grow(surface::Biome::Taiga, {.kind = PieceKind::Birch, .chance = 0.1});
    const Vec3 foot = random_directions(1, 52)[0] * kGround;
    const PieceModels lazy(catalogue, ball.shell_thickness(), true), made(catalogue, ball.shell_thickness(), true),
        read(catalogue, ball.shell_thickness(), true), again(catalogue, ball.shell_thickness(), true);
    made.prepare(folder, {});
    CHECK(std::distance(std::filesystem::directory_iterator(folder), {}) == 1);
    read.prepare(folder, {});
    const auto same = [&](const PieceModels& other) {
        for (const bool bare : {false, true}) {
            for (std::uint8_t age = 0; age < kTreeAges; ++age) {
                const PieceModels::Key key{bare ? PieceKind::Birch : PieceKind::SnowySpruce, age, bare};
                for (const int level : {0, 1, 2}) {
                    CHECK(!lazy.cells(key, ball, foot, 1.0, 0).empty());
                    CHECK(lazy.cells(key, ball, foot, 1.0, level) == other.cells(key, ball, foot, 1.0, level));
                }
            }
        }
    };
    same(made);
    same(read);
    // A file cut short is made again.
    for (const auto& file : std::filesystem::directory_iterator(folder)) {
        std::filesystem::resize_file(file.path(), std::filesystem::file_size(file.path()) / 2);
    }
    again.prepare(folder, {});
    same(again);
    std::filesystem::remove_all(folder);
}
