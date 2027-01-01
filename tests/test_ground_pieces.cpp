// Tests of what stands on the ground of the biomes: its cells are the
// ball's, none of them loose in the air, and the same from the same seed.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <numeric>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace sphorex;
using namespace sphorex::procgen;
using namespace sphorex_test;

namespace {

/// The Earth, in cells of 0.9 m.
const DeepBall& earth() {
    static const DeepBall ball({.radius = 6'391'000.0, .depth = 45});
    return ball;
}
constexpr double kGround = 6'371'200.0;

/// Do its cells all hang from the ground by their corners?
bool all_from_the_ground(const DeepBall& ball, const std::vector<PieceCell>& cells, const Vec3& foot) {
    std::vector<std::size_t> to(cells.size() + 1);  // the last: the ground
    std::iota(to.begin(), to.end(), std::size_t{0});
    const auto root = [&](std::size_t i) {
        while (to[i] != i) i = to[i] = to[to[i]];
        return i;
    };
    std::map<std::tuple<long, long, long, std::uint32_t>, std::size_t> corners;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (ball.boundary(cells[i].id.shell) < kGround + 0.6) to[root(i)] = root(cells.size());
        const std::array<Vec3, 4> c = ball.quad(cells[i].id).at;
        for (std::size_t k = 0; k < 4; ++k) {
            const Vec3 p = (c[k] - foot.normalized()) * (kGround * 10.0);  // to the decimetre
            for (const unsigned up : {0u, 1u}) {
                const auto [at, fresh] = corners.try_emplace(
                    {std::lround(p.x), std::lround(p.y), std::lround(p.z), cells[i].id.shell + up}, i);
                if (!fresh) to[root(i)] = root(at->second);
            }
        }
    }
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (root(i) != root(cells.size())) return false;
    }
    return true;
}

}  // namespace

TEST_CASE(ground_pieces_are_cells_of_the_ball_none_loose) {
    const DeepBall& ball = earth();
    const std::vector<Vec3> places = random_directions(3, 31);
    for (std::size_t k = 0; k < kPieceKinds; ++k) {
        const auto kind = static_cast<PieceKind>(k);
        CHECK(std::string(to_string(kind)) != "unknown");
        for (std::size_t p = 0; p < places.size(); ++p) {
            const Vec3 foot = places[p] * kGround;
            const std::vector<PieceCell> cells = piece_cells(ball, kind, foot, p);
            CHECK(!cells.empty());
            bool over = false;
            for (std::size_t i = 0; i < cells.size(); ++i) {
                CHECK(ball.is_cell(cells[i].id));
                CHECK(i == 0 || cells[i - 1].id < cells[i].id);  // each once, in order
                CHECK(cells[i].material != terrain::DeepMaterial::Air &&
                      cells[i].material != terrain::DeepMaterial::Water);
                CHECK(ball.boundary(cells[i].id.shell) > kGround - kRootsM - 2.0);
                over = over || ball.boundary(cells[i].id.shell) > kGround;
            }
            CHECK(over);
            if (!all_from_the_ground(ball, cells, foot)) {
                std::printf("%s at place %zu has cells loose in the air\n", to_string(kind), p);
                CHECK(false);
            }
        }
    }
}

TEST_CASE(ground_pieces_trees_keep_their_crowns) {
    using terrain::DeepMaterial;
    const std::vector<Vec3> places = random_directions(20, 32);
    for (const auto& [kind, leaves] :
         {std::pair{PieceKind::GiantTree, DeepMaterial::GiantLeaves}, {PieceKind::JungleTree, DeepMaterial::JungleLeaves},
          {PieceKind::Palm, DeepMaterial::PalmLeaves}, {PieceKind::Oak, DeepMaterial::Leaves},
          {PieceKind::Birch, DeepMaterial::BirchLeaves}, {PieceKind::Spruce, DeepMaterial::Needles},
          {PieceKind::Acacia, DeepMaterial::DryLeaves}, {PieceKind::Baobab, DeepMaterial::BaobabLeaves},
          {PieceKind::Banyan, DeepMaterial::BanyanLeaves}, {PieceKind::FloweringTree, DeepMaterial::Blossom},
          {PieceKind::Cecropia, DeepMaterial::CecropiaLeaves}, {PieceKind::TreeFern, DeepMaterial::FernFronds},
          {PieceKind::Beech, DeepMaterial::BeechLeaves}, {PieceKind::Poplar, DeepMaterial::PoplarLeaves},
          {PieceKind::Pine, DeepMaterial::PineNeedles}, {PieceKind::Larch, DeepMaterial::LarchNeedles},
          {PieceKind::Olive, DeepMaterial::OliveLeaves}, {PieceKind::Willow, DeepMaterial::WillowLeaves},
          {PieceKind::Mangrove, DeepMaterial::MangroveLeaves},
          {PieceKind::MountainPine, DeepMaterial::MountainPineNeedles},
          {PieceKind::Cypress, DeepMaterial::CypressNeedles}, {PieceKind::StonePine, DeepMaterial::StonePineNeedles},
          {PieceKind::Sequoia, DeepMaterial::SequoiaNeedles}, {PieceKind::DragonTree, DeepMaterial::DragonTreeLeaves}}) {
        for (std::size_t p = 0; p < places.size(); ++p) {
            const auto cells = piece_cells(earth(), kind, places[p] * kGround, p);
            const auto crown = std::ranges::count(cells, leaves, &PieceCell::material);
            CHECK(crown > 30);
            if (crown <= 30) std::printf("%s at place %zu: %td cells of leaves\n", to_string(kind), p, crown);
        }
    }
}

TEST_CASE(ground_pieces_trunks_bend_up_to_their_crowns) {
    // Of palms, acacias, oaks, pines, olives, willows and mangroves: some more than others, all hanging
    // together, and with their crowns in coarser cells too.
    using terrain::DeepMaterial;
    const std::vector<Vec3> places = random_directions(60, 34);
    for (const PieceKind kind : {PieceKind::Palm, PieceKind::Acacia, PieceKind::Oak, PieceKind::Pine, PieceKind::Olive,
                                 PieceKind::Willow, PieceKind::Mangrove}) {
        double least = 1e9, most = 0.0;
        for (std::size_t p = 0; p < places.size(); ++p) {
            const Vec3 foot = places[p] * kGround;
            std::array<Vec3, 3> tops;  // the middle of the leaves, by level
            for (const int level : {0, 1, 2}) {
                const auto cells = piece_cells(earth(), kind, foot, p, level);
                Vec3 leaves{}, bark{};
                double n = 0.0, stem = 0.0;
                for (const PieceCell& cell : cells) {
                    DeepCellId id = cell.id;
                    id.depth = static_cast<std::uint8_t>(id.depth - 2 * level);
                    id.path >>= 2 * level;
                    const Vec3 middle = path_quad(id.base, id.depth, id.path).middle() * kGround;
                    if (cell.material != DeepMaterial::Bark) {
                        leaves = leaves + middle;
                        ++n;
                    } else if (earth().boundary(cell.id.shell) < kGround + 1.0) {
                        bark = bark + middle;
                        ++stem;
                    }
                }
                CHECK(n > 0.0 && stem > 0.0);
                if (n == 0.0 || stem == 0.0) {
                    std::printf("%s at place %zu, level %d: no crown or no foot\n", to_string(kind), p, level);
                    continue;
                }
                tops[static_cast<std::size_t>(level)] = leaves * (1.0 / n);
                if (level > 0) continue;
                const double lean = (leaves * (1.0 / n) - bark * (1.0 / stem)).length();
                least = std::min(least, lean);
                most = std::max(most, lean);
                CHECK(all_from_the_ground(earth(), cells, foot));
            }
            // The crown stays where it is from one level to the next.
            CHECK((tops[1] - tops[0]).length() < 2.5);
            CHECK((tops[2] - tops[0]).length() < 4.5);
        }
        std::printf("    %s: crowns %.1f to %.1f m off their feet\n", to_string(kind), least, most);
        CHECK(kind == PieceKind::Mangrove || most - least > 0.8);  // which stands on roots all around
    }
}

TEST_CASE(ground_pieces_trunks_are_as_thick_in_smaller_cells) {
    // Of trees whose trunk is a stem, a column of cells of 0.9 m, and of others
    // with a thick one: in cells of half a metre and less, and in the levels
    // over them up to that size, they are no thinner.
    using enum PieceKind;
    const Vec3 up = random_directions(1, 36)[0];
    for (const int depth : {46, 48, 50}) {
        const DeepBall ball({.radius = 6'391'000.0, .depth = depth});
        for (const PieceKind kind : {JungleTree, Palm, FloweringTree, Cecropia, Birch, Larch, Pine, Acacia, StonePine,
                                     GiantTree, Baobab, Oak}) {
            for (int level = 0; std::ldexp(ball.shell_thickness(), level) < 0.95; ++level) {
                const auto cells = piece_cells(ball, kind, up * kGround, 1, level);
                double area = 0.0;  // of its cells 1.5 m over the ground (m2)
                for (const PieceCell& cell : cells) {
                    const double from = ball.boundary(cell.id.shell) - kGround;
                    if (from > 1.5 || from + std::ldexp(ball.shell_thickness(), level) <= 1.5) continue;
                    area += 4.0 * kPi * kGround * kGround / (24.0 * std::exp2(cell.id.depth - 2 * level));
                }
                const bool thick = kind == GiantTree || kind == Baobab || kind == Oak;
                CHECK(area > (thick ? 3.0 : 0.4));
                if (area <= (thick ? 3.0 : 0.4)) {
                    std::printf("%s, depth %d, level %d: %.2f m2 of trunk\n", to_string(kind), depth, level, area);
                }
            }
        }
    }
}

TEST_CASE(ground_pieces_trunks_go_on_within_narrow_crowns) {
    // Seen through the gaps between the leaves, but never out of them.
    using terrain::DeepMaterial;
    const std::vector<Vec3> places = random_directions(20, 35);
    for (const auto& [kind, wood, share] : {std::tuple{PieceKind::Poplar, DeepMaterial::Bark, 0.65},
                                            {PieceKind::Larch, DeepMaterial::Bark, 0.55},
                                            {PieceKind::Spruce, DeepMaterial::Bark, 0.6},
                                            {PieceKind::SnowySpruce, DeepMaterial::Bark, 0.6},
                                            {PieceKind::Beech, DeepMaterial::PaleBark, 0.6}}) {
        for (std::size_t p = 0; p < places.size(); ++p) {
            const auto cells = piece_cells(earth(), kind, places[p] * kGround, p);
            double top = 0.0, wood_top = 0.0;
            for (const PieceCell& cell : cells) {
                const double height = earth().boundary(cell.id.shell + 1) - kGround;
                top = std::max(top, height);
                if (cell.material == wood) wood_top = std::max(wood_top, height);
            }
            const bool high = wood_top > share * top && wood_top < top - 1.0;
            CHECK(high);
            if (!high) std::printf("%s at place %zu: wood to %.1f of %.1f m\n", to_string(kind), p, wood_top, top);
            // High in the crown, there are leaves over each column of wood.
            for (const PieceCell& cell : cells) {
                if (cell.material != wood || earth().boundary(cell.id.shell) - kGround < 0.6 * wood_top) continue;
                CHECK(std::ranges::any_of(cells, [&](const PieceCell& over) {
                    return over.id.path == cell.id.path && over.id.base == cell.id.base &&
                           over.id.shell > cell.id.shell && over.material != wood;
                }));
            }
            // In coarser cells, as wide as the crown, it does not take its place.
            const auto coarse = piece_cells(earth(), kind, places[p] * kGround, p, 2);
            const auto leaves = std::ranges::count_if(coarse, [&](const PieceCell& c) { return c.material != wood; });
            CHECK(leaves > 0);
        }
    }
}

TEST_CASE(ground_pieces_trees_have_leaves_of_their_own) {
    // No two species share a material but for the bark.
    using enum PieceKind;
    using terrain::DeepMaterial;
    const Vec3 foot = random_directions(1, 33)[0] * kGround;
    std::vector<DeepMaterial> seen;
    for (const PieceKind kind : {GiantTree, JungleTree, Palm, Oak, Birch, Spruce, Acacia, Baobab, Banyan, FloweringTree,
                                 Cecropia, TreeFern, Beech, Poplar, Pine, Larch, Olive, Willow, Mangrove, MountainPine,
                                 Cypress, StonePine, Sequoia, DragonTree}) {
        std::vector<DeepMaterial> its;
        for (const PieceCell& cell : piece_cells(earth(), kind, foot, 1)) {
            if (cell.material == DeepMaterial::Bark || cell.material == DeepMaterial::PaleBark) continue;
            if (std::ranges::find(its, cell.material) == its.end()) its.push_back(cell.material);
        }
        CHECK(its.size() == 1);
        for (const DeepMaterial m : its) {
            CHECK(std::ranges::find(seen, m) == seen.end());
            seen.push_back(m);
        }
    }
}

TEST_CASE(ground_pieces_trees_have_ages) {
    // Of each age another outline, all hanging together, bare or not.
    using terrain::DeepMaterial;
    const DeepBall& ball = earth();
    const PieceCatalogue catalogue;
    const std::vector<Vec3> places = random_directions(12, 38);
    const auto is_wood = [](DeepMaterial m) {
        return m == DeepMaterial::Bark || m == DeepMaterial::PaleBark || m == DeepMaterial::Moss;
    };
    int kinds = 0;
    for (std::size_t k = 0; k < kPieceKinds; ++k) {
        const auto kind = static_cast<PieceKind>(k);
        CHECK(static_cast<bool>(catalogue.piece(kind).aged) == has_ages(kind));
        if (!has_ages(kind)) {
            Random random(1);
            CHECK_THROWS(aged_design(kind, TreeAge::Old, random));
            continue;
        }
        ++kinds;
        std::array<double, kTreeAges> height{}, crown{};
        int lost = 0;
        int coarser = 0, crowned = 0;  // in coarser cells, and those with a crown there
        for (std::size_t a = 0; a < kTreeAges; ++a) {
            const auto age = static_cast<TreeAge>(a);
            CHECK(std::string(to_string(age)) != "unknown");
            for (const bool bare : {false, true}) {
                if (bare && !sheds_leaves(kind)) {
                    Random random(1);
                    CHECK_THROWS(aged_design(kind, age, random, true));
                    continue;
                }
                for (std::size_t p = 0; p < places.size(); ++p) {
                    Random random(p), again(p);
                    const Vec3 foot = places[p] * kGround;
                    const modelling::Piece piece = aged_design(kind, age, random, bare);
                    CHECK(piece.reach <= catalogue.piece(kind).reach_m && piece.height <= catalogue.piece(kind).height_m);
                    const auto cells = piece_cells(ball, piece, foot, p);
                    CHECK(cells == piece_cells(ball, aged_design(kind, age, again, bare), foot, p));
                    CHECK(!cells.empty() && all_from_the_ground(ball, cells, foot));
                    double top = 0.0, leaves = 0.0;
                    for (const PieceCell& c : cells) {
                        top = std::max(top, ball.boundary(c.id.shell + 1) - kGround);
                        leaves += is_wood(c.material) ? 0.0 : 1.0;
                    }
                    const bool leafy = !bare && age != TreeAge::Dead && age != TreeAge::Stump;
                    // One acacia in a hundred has its trunk part between two cells, and is lost over it.
                    if (kind == PieceKind::Acacia && leafy && leaves == 0.0) {
                        ++lost;
                        continue;
                    }
                    CHECK((leaves > 0.0) == leafy);
                    CHECK(top <= piece.height + 1.0);  // not cut
                    for (const int level : {1, 2}) {
                        Random once_more(p);
                        const auto coarse = piece_cells(ball, aged_design(kind, age, once_more, bare), foot, p, level);
                        // A stump may be a cell in both.
                        CHECK(coarse.size() < cells.size() || (coarse.size() == cells.size() && cells.size() < 8));
                        if (age != TreeAge::Young && age != TreeAge::Old) continue;
                        if (bare) continue;
                        crowned += std::ranges::any_of(coarse, [&](const PieceCell& c) { return !is_wood(c.material); }) ? 1 : 0;
                        ++coarser;
                    }
                    if (bare) continue;
                    height[a] += top / static_cast<double>(places.size());
                    crown[a] += leaves / static_cast<double>(places.size());
                }
            }
        }
        CHECK(lost <= 2);
        // Those of narrow or low crowns, as young olives, may fall between the
        // corners of the coarsest, and the baobabs' tufts do.
        if (crowned < 0.8 * coarser) std::printf("    %s: %d of %d with a crown\n", to_string(kind), crowned, coarser);
        CHECK(crowned >= (kind == PieceKind::Baobab || kind == PieceKind::Olive ? 0.6 : 0.8) * coarser);
        const auto of = [](const auto& by_age, TreeAge age) { return by_age[static_cast<std::size_t>(age)]; };
        CHECK(of(height, TreeAge::Stump) < of(height, TreeAge::Sapling));
        CHECK(of(height, TreeAge::Sapling) < 0.6 * of(height, TreeAge::Young));
        CHECK(of(height, TreeAge::Young) < 0.8 * of(height, TreeAge::Mature));
        CHECK(of(height, TreeAge::Old) >= of(height, TreeAge::Mature));
        CHECK(of(height, TreeAge::Dead) < of(height, TreeAge::Mature));
        if (!(of(crown, TreeAge::Sapling) < of(crown, TreeAge::Young) && of(crown, TreeAge::Young) < of(crown, TreeAge::Mature))) {
            std::printf("    %s: crowns of %.0f, %.0f and %.0f cells\n", to_string(kind), of(crown, TreeAge::Sapling),
                        of(crown, TreeAge::Young), of(crown, TreeAge::Mature));
        }
        CHECK(of(crown, TreeAge::Sapling) < of(crown, TreeAge::Young) && of(crown, TreeAge::Young) < of(crown, TreeAge::Mature));
    }
    CHECK(kinds == 23);
}

TEST_CASE(ground_pieces_snow_lies_in_drifts) {
    // On some of what faces the sky on a spruce, more on one than on another.
    double least = 1.0, most = 0.0;
    const Vec3 foot = random_directions(1, 6)[0] * kGround;
    for (std::uint64_t seed = 0; seed < 20; ++seed) {
        const auto cells = piece_cells(earth(), PieceKind::SnowySpruce, foot, seed);
        std::size_t open = 0, snowy = 0;
        for (const PieceCell& cell : cells) {
            DeepCellId over = cell.id;
            ++over.shell;
            if (std::ranges::binary_search(cells, over, {}, &PieceCell::id)) continue;
            ++open;
            if (cell.material == terrain::DeepMaterial::Snow) ++snowy;
        }
        const double share = static_cast<double>(snowy) / static_cast<double>(open);
        CHECK(share > 0.05 && share < 0.95);
        least = std::min(least, share);
        most = std::max(most, share);
    }
    CHECK(most - least > 0.2);
}

TEST_CASE(ground_pieces_follow_their_seed) {
    const Vec3 foot = random_directions(1, 5)[0] * kGround;
    const auto oak = piece_cells(earth(), PieceKind::Oak, foot, 7);
    CHECK(oak == piece_cells(earth(), PieceKind::Oak, foot, 7));
    CHECK(oak != piece_cells(earth(), PieceKind::Oak, foot, 8));
    CHECK_THROWS(piece_cells(earth(), PieceKind::Oak, foot * 2.0, 7));
    CHECK_THROWS(piece_cells(earth(), PieceKind::Oak, Vec3{}, 7));
}

TEST_CASE(ground_pieces_hedges_run_along_their_heading) {
    for (const Vec3& up : random_directions(5, 35)) {
        const Vec3 foot = up * kGround;
        const Vec3 east = Vec3{0.0, 0.0, 1.0}.cross(up).normalized(), north = up.cross(east);
        for (const double heading : {0.0, 0.8, 2.1}) {
            const Vec3 along = east * std::cos(heading) + north * std::sin(heading);
            const Vec3 across = up.cross(along);
            double length = 0.0, width = 0.0;
            for (const PieceCell& cell : piece_cells(earth(), PieceKind::Hedge, foot, 3, 0, heading)) {
                const Vec3 off = (earth().quad(cell.id).middle() - up) * kGround;
                length = std::max(length, std::abs(dot(off, along)));
                width = std::max(width, std::abs(dot(off, across)));
            }
            CHECK(length > 3.5 && length < 7.0);
            CHECK(width < 0.75 * length);
        }
    }
}

TEST_CASE(ground_pieces_of_every_biome_on_land) {
    std::array<bool, kPieceKinds> used{};
    for (std::size_t b = 0; b < surface::kBiomeCount; ++b) {
        const auto biome = static_cast<surface::Biome>(b);
        CHECK(pieces_of(biome).empty() == (biome == surface::Biome::Sea));
        for (const PieceKind kind : pieces_of(biome)) used[static_cast<std::size_t>(kind)] = true;
    }
    for (const bool one : used) CHECK(one);
}

TEST_CASE(ground_pieces_bare_trees_are_of_wood_alone_and_hang_together) {
    const DeepBall& ball = earth();
    int kinds = 0;
    for (std::size_t k = 0; k < kPieceKinds; ++k) {
        const auto kind = static_cast<PieceKind>(k);
        if (!sheds_leaves(kind)) {
            Random random(1);
            CHECK_THROWS(bare_design(kind, random));
            continue;
        }
        ++kinds;
        for (std::uint64_t seed = 0; seed < 6; ++seed) {
            Random random(seed), again(seed), leafy_draws(seed);
            const modelling::Piece bare = bare_design(kind, random);
            const modelling::Piece leafy = piece_design(kind, leafy_draws);
            CHECK(bare.reach == leafy.reach && bare.height == leafy.height);
            const Vec3 foot = random_directions(6, 37)[seed] * kGround;
            const std::vector<PieceCell> cells = piece_cells(ball, bare, foot, seed);
            CHECK(cells == piece_cells(ball, bare_design(kind, again), foot, seed));
            CHECK(all_from_the_ground(ball, cells, foot));
            CHECK(cells.size() < piece_cells(ball, leafy, foot, seed).size());
            double top = 0.0, out = 0.0;
            for (const PieceCell& c : cells) {
                CHECK(c.material == terrain::DeepMaterial::Bark || c.material == terrain::DeepMaterial::PaleBark);
                top = std::max(top, ball.boundary(c.id.shell + 1) - kGround);
                out = std::max(out, (ball.quad(c.id).middle() - foot.normalized()).length() * kGround);
            }
            CHECK(top > 0.5 * leafy.height && out > 0.9);  // it has boughs, a cell out at least
            for (const int level : {1, 2}) CHECK(!piece_cells(ball, bare, foot, seed, level).empty());
        }
    }
    CHECK(kinds == 6);
}

TEST_CASE(ground_pieces_open_their_leaves_in_fine_cells) {
    const auto grown = [](int depth, int level, bool gaps) {
        const DeepBall ball({.radius = 6'391'000.0, .depth = depth});
        Random random(5);
        return piece_cells(ball, piece_design(PieceKind::Oak, random), Vec3{0.6, -0.48, 0.64} * 6'371'000.0, 5, level, gaps);
    };
    const auto wood = [](const std::vector<PieceCell>& cells) {
        return std::ranges::count_if(cells, [](const PieceCell& c) { return !terrain::is_foliage(c.material); });
    };
    // Of cells of 16 cm, and twice as large: another crown, not much larger or
    // smaller, on about the same wood, some of it seen where leaves were.
    for (const int level : {0, 1}) {
        const std::vector<PieceCell> whole = grown(50, level, false), open = grown(50, level, true);
        CHECK(open != whole && 2 * open.size() > whole.size() && 4 * open.size() < 5 * whole.size());
        CHECK(std::abs(static_cast<double>(wood(open)) / static_cast<double>(wood(whole)) - 1.0) < 0.2);
    }
}

TEST_CASE(ground_pieces_keep_the_underside_of_their_crowns_at_every_level) {
    // Seen from under, a crown that comes near gets finer, but stays where it is.
    const DeepBall ball({.radius = 6.391e6, .depth = 52});
    const Vec3 foot = Vec3{0.3, -0.5, 0.8}.normalized() * 6.37e6;
    for (const PieceKind kind : {PieceKind::Oak, PieceKind::JungleTree, PieceKind::Birch, PieceKind::Willow, PieceKind::Acacia, PieceKind::Beech, PieceKind::Palm, PieceKind::TreeFern}) {
        // The lowest leaf of each column of a level.
        const auto undersides = [&](int level) {
            Random random(3);
            std::map<std::uint64_t, double> out;
            for (const PieceCell& c : piece_cells(ball, piece_design(kind, random), foot, 3, level, true)) {
                if (!terrain::is_foliage(c.material)) continue;
                const double at = ball.boundary(c.id.shell);
                const auto [it, added] = out.try_emplace(c.id.path >> (2 * level), at);
                it->second = std::min(it->second, at);
            }
            return out;
        };
        std::map<std::uint64_t, double> finer = undersides(0);
        for (const int level : {1, 2, 3}) {
            std::map<std::uint64_t, double> coarser = undersides(level);
            double off = 0.0, up = 0.0;
            std::size_t columns = 0;
            for (const auto& [path, at] : finer) {
                const auto over = coarser.find(path >> 2);
                if (over == coarser.end()) continue;
                off += std::abs(over->second - at);
                up += over->second - at;
                ++columns;
            }
            CHECK(columns > 0);
            // No more than the cells are coarse, and neither up nor down.
            const double all = static_cast<double>(std::max<std::size_t>(1, columns));
            const double cell = std::ldexp(ball.shell_thickness(), level);
            if (off / all >= 0.85 * cell) std::printf("    %s, level %d: %.2f cells off\n", to_string(kind), level, off / all / cell);
            CHECK(off / all < 0.85 * cell);
            CHECK(std::abs(up / all) < 0.35 * cell);
            finer = std::move(coarser);
        }
    }
}

TEST_CASE(ground_pieces_keep_their_crowns_as_high_at_every_level) {
    // Wherever the ground is within the cells of each level, which stand it on
    // a boundary of their own: the crown does not go up and down with it.
    const DeepBall ball({.radius = 6.391e6, .depth = 52});
    const Vec3 up = Vec3{0.3, -0.5, 0.8}.normalized();
    for (const double over : {0.0, 0.2, 0.4, 0.55}) {
        const double ground = 6.37e6 + over;
        std::vector<double> middles;
        for (const int level : {1, 2, 3}) {
            Random random(3);
            const modelling::Piece tree = piece_design(static_cast<PieceKind>(3), random);
            const double half = 0.5 * std::ldexp(ball.shell_thickness(), level);
            double sum = 0.0;
            std::size_t leaves = 0;
            for (const PieceCell& c : piece_cells(ball, tree, up * ground, 3, level)) {
                if (!terrain::is_foliage(c.material)) continue;
                sum += ball.boundary(c.id.shell) + half - ground;
                ++leaves;
            }
            CHECK(leaves > 0);
            middles.push_back(sum / static_cast<double>(std::max<std::size_t>(1, leaves)));
        }
        const auto [least, most] = std::ranges::minmax(middles);
        CHECK(most - least < 0.15);  // of cells of up to 0.64 m
    }
}
