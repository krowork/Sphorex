// The designs of the bushes, the cacti, the stones and the ice: see
// piece_designs.hpp. The order a design draws from `random` in is part of it.
#include "piece_designs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace sphorex::procgen::designs {

using M = terrain::DeepMaterial;
using namespace modelling;

Piece bush(Random& random, const Draw& draw) {
    const double size = draw.size;
    return {{part(M::BushLeaves, crown(random, {0.0, 0.0, 0.5}, {1.5 * size, 1.5 * size, 1.5}, 3, 0.9), true)},
            4.0,
            3.5};
}

Piece dry_bush(Random&, const Draw& draw) {
    const double size = draw.size;
    return {{part(M::DryLeaves, ellipsoid({0.0, 0.0, 0.0}, {1.25 * size, 1.25 * size, 1.4}), true)}, 3.0, 2.5};
}

Piece dwarf_shrub(Random&, const Draw& draw) {
    const double turn = draw.turn;
    return {{part(M::Shrub, all_of({ellipsoid({0.0, 0.0, 0.0}, {1.3, 1.3, 1.1}),
                                    ellipsoid(around(turn, 1.5, 0.0), {1.3, 1.3, 1.1})}), true)},
            4.0,
            2.0};
}

Piece hedge(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const double a = draw.heading.value_or(turn);
    const Vec3 along = around(a, 1.0, 0.0), side = around(a + kTurn / 4.0, 1.0, 0.0);
    // Bushes of many sizes, each a little off the line, close enough to
    // grow together.
    std::vector<Solid> bushes;
    for (int i = -2; i <= 2; ++i) {
        const double wide = random.uniform(1.35, 1.8);
        bushes.push_back(ellipsoid(along * (1.9 * i * size + random.uniform(-0.3, 0.3)) +
                                       side * random.uniform(-0.6, 0.6) + Vec3{0.0, 0.0, 0.5},
                                   {wide, wide, random.uniform(1.4, 2.4)}));
    }
    return {{part(M::BushLeaves, all_of(std::move(bushes)), true)}, 7.0, 3.5};
}

Piece fallen_log(Random&, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const Vec3 half = around(turn, 3.6 * size, 0.0);
    return {{part(M::Bark, rod(half * -1.0 + Vec3{0.0, 0.0, 0.3}, half + Vec3{0.0, 0.0, 0.3}, 1.1, 0.95), true,
                  M::Moss, 0.5)},
            6.0,
            2.5};
}

Piece saguaro(Random&, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const double h = 8.5 * size;
    // Two arms: out from the stem, then up.
    std::vector<Part> parts{stem(M::Cactus, 0.0, h, true)};
    for (const auto& [a, from, to] : {std::array{turn, 0.35 * h, 0.8 * h}, std::array{turn + 2.8, 0.5 * h, 0.95 * h}}) {
        const Vec3 elbow = around(a, 2.0, from);
        parts.push_back(part(M::Cactus, all_of({rod({0.0, 0.0, from}, elbow, 0.85, 0.85),
                                                rod(elbow, {elbow.x, elbow.y, to}, 0.85, 0.85)})));
    }
    return {std::move(parts), 4.0, h + 2.0};
}

Piece barrel_cactus(Random&, const Draw&) {
    return {{stem(M::Cactus, 0.0, 0.95, true)}, 2.0, 2.5};
}

Piece termite_mound(Random&, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const double h = 4.2 * size;
    return {{part(M::Clay, all_of({turned(1.7, [h](double z) { return z > h ? -1.0 : 1.7 * (1.0 - 0.9 * z / h); }),
                                   ellipsoid(around(turn, 1.1, 0.0), {1.0, 1.0, 0.55 * h})}), true)},
            3.0,
            h + 1.0};
}

Piece boulder(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const std::optional<M> cap = draw.kind == PieceKind::MossyBoulder   ? std::optional(M::Moss)
                                 : draw.kind == PieceKind::SnowyBoulder ? std::optional(M::Snow)
                                                                   : std::nullopt;
    const double r = 2.3 * size;
    const Vec3 beside = around(turn, 1.7 * r, 0.0);
    return {{part(M::Rock, all_of({stone(random, {0.0, 0.0, 0.4}, {1.2 * r, r, 0.95 * r}),
                                   stone(random, beside, {0.6 * r, 0.6 * r, 0.6 * r})}), true, cap,
                  draw.kind == PieceKind::MossyBoulder ? 0.6 : 1.0)},
            4.0 * r,
            3.0 * r};
}

Piece standing_stones(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    std::vector<Solid> stones;
    for (int i = 0; i < 4; ++i) {
        const double a = turn + kTurn * i / 4.0;
        const double h = random.uniform(2.5, 5.5) * size;
        stones.push_back(stone(random, around(a, 2.4, 0.4 * h), {1.4, 1.4, 0.6 * h}));
    }
    return {{part(M::Rock, all_of(std::move(stones)), true)}, 6.0, 8.0};
}

Piece sandstone_arch(Random&, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const Vec3 along = around(turn, 1.0, 0.0), across = around(turn + kTurn / 4.0, 1.0, 0.0);
    // Half a ring, thicker at its feet than over its opening.
    return {{part(M::Sandstone, Solid([=](const Vec3& p) {
                const double x = dot(p, along) / size, y = dot(p, across) / size, z = p.z / size;
                const double outer = 1.0 - std::hypot(x / 7.4, z / 8.6);
                const double inner = std::hypot((x - 0.4) / 4.4, z / 5.6) - 1.0;
                return size * std::min({6.0 * outer, 4.0 * inner, 1.7 + 0.1 * std::abs(x) - std::abs(y)});
            }), true)},
            10.0,
            11.0};
}

Piece sandstone_spire(Random&, const Draw& draw) {
    const double size = draw.size;
    const double h = 11.0 * size;
    return {{part(M::Sandstone, turned(3.4, [h](double z) {
                      const double t = z / h;
                      if (t > 1.0) return -1.0;
                      if (t > 0.8) return 2.5;                 // the cap
                      if (t > 0.6) return 1.35;                // its neck
                      return 3.4 - 2.6 * t - (std::fmod(z, 3.0) < 1.0 ? 0.4 : 0.0);  // in beds
                  }), true)},
            5.0,
            h + 1.0};
}

Piece ice_blocks(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    std::vector<Solid> blades;
    for (int i = 0; i < 4; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.2, 0.2)) / 4.0;
        const Vec3 lean = Vec3{0.35 * std::cos(a), 0.35 * std::sin(a), 1.0}.normalized();
        const Vec3 side = around(a + kTurn / 4.0, 1.0, 0.0);
        const Vec3 face = cross(side, lean).normalized();
        const double h = random.uniform(3.0, 6.5) * size;
        blades.push_back(cut_block(around(a, 2.0, 0.0), {{side, 1.8}, {side * -1.0, 1.8}, {face, 1.2},
                                                         {face * -1.0, 1.2}, {(lean + side * 0.5).normalized(), h}}));
    }
    return {{part(M::Ice, all_of(std::move(blades)), true, M::Snow)}, 8.0, 10.0};
}

}  // namespace sphorex::procgen::designs
