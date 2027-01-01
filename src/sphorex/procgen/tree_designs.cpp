// The designs of the trees: see piece_designs.hpp. The order a design draws from
// `random` in is part of it: another gives other trees for the same seeds.
#include "piece_designs.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace sphorex::procgen::designs {

using M = terrain::DeepMaterial;
using namespace modelling;

Piece giant_tree(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const double h = 27.0 * size;
    std::vector<Part> parts;
    parts.push_back(part(M::PaleBark, turned(1.9, [h](double z) { return z > h ? -1.0 : 1.9 - 0.6 * z / h; }), true));
    // Buttresses: walls that rise to the trunk.
    for (int i = 0; i < 5; ++i) {
        const double a = turn + kTurn * i / 5.0;
        const Vec3 out = around(a, 1.0, 0.0), side = around(a + kTurn / 4.0, 1.0, 0.0);
        parts.push_back(part(M::PaleBark, Solid([=](const Vec3& p) {
            const double along = dot(p, out);
            return std::min({0.75 - std::abs(dot(p, side)), along, 5.2 - along - 0.75 * p.z});
        }, 5.3, 7.0), true));
    }
    // Boughs to the layers of the crown.
    std::vector<Solid> leaves{ellipsoid({0.0, 0.0, h + 1.0}, {7.0, 7.0, 2.8})};
    for (int i = 0; i < 5; ++i) {
        const double a = turn + 0.5 + kTurn * (i + random.uniform(-0.2, 0.2)) / 5.0;
        const double z = h - random.uniform(1.0, 6.0);
        const double out = random.uniform(6.0, 8.0);
        parts.push_back(part(M::PaleBark, rod({0.0, 0.0, z - 4.0}, around(a, out - 1.0, z), 1.1, 1.0)));
        leaves.push_back(ellipsoid(around(a, out, z + 0.8), {4.6, 4.6, 2.0}));
    }
    parts.push_back(part(M::GiantLeaves, all_of(std::move(leaves))));
    return {std::move(parts), 14.0, h + 5.0, h};
}

Piece jungle_tree(Random& random, const Draw& draw) {
    const double turn = draw.turn, tall = draw.tall;
    const double h = 13.0 * tall;
    return {{stem(M::Bark, 0.0, h),
             part(M::JungleLeaves, crown(random, {0.0, 0.0, h}, {3.6, 3.6, 2.6}, 5, 2.3)),
             part(M::JungleLeaves, crown(random, around(turn, 1.2, h + 3.2), {2.8, 2.8, 1.8}, 3, 1.7))},
            8.0,
            h + 7.0};
}

Piece palm(Random& random, const Draw& draw) {
    const double tall = draw.tall;
    const double h = 11.0 * tall;
    // Out from the foot, then more and more upright.
    const double lean = h * random.uniform(0.04, 0.3);
    const Path path = bent(h, random.uniform(0.0, kTurn), lean, 1.8);
    return {{bent_stem(M::Bark, h, path), part(M::PalmLeaves, fronds(random, path(h) + Vec3{0.0, 0.0, h}, 19, {}))},
            6.0 + lean,
            h + 4.0};
}

Piece tree_fern(Random& random, const Draw& draw) {
    const double tall = draw.tall;
    const double h = 3.8 * tall;
    return {{stem(M::Bark, 0.0, h), part(M::FernFronds, fronds(random, {0.0, 0.0, h}, 14,
                                       {.length = 3.1, .half_wide = 0.5, .highest = 1.0, .lowest = 0.15, .bend = 1.3}))}, 4.6, h + 4.0};
}

Piece banyan(Random& random, const Draw& draw) {
    const double turn = draw.turn, tall = draw.tall;
    const double h = 9.0 * tall;
    std::vector<Part> parts{part(M::Bark, turned(1.8, [h](double z) { return z > h ? -1.0 : 1.8 - 0.4 * z / h; }), true)};
    // Roots come down from its boughs and are trunks in their turn.
    std::vector<Solid> leaves{ellipsoid({0.0, 0.0, h + 1.2}, {5.0, 5.0, 3.0})};
    for (int i = 0; i < 6; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.2, 0.2)) / 6.0;
        const double out = random.uniform(3.8, 5.6);
        const double z = h + random.uniform(-0.6, 0.8);
        parts.push_back(part(M::Bark, rod({0.0, 0.0, h - 2.5}, around(a, out, z), 1.0, 0.95)));
        if (i % 2 == 0) parts.push_back(part(M::Bark, rod(around(a, out, 0.0), around(a, out, z), 0.9, 0.9), true));
        leaves.push_back(ellipsoid(around(a, out, z + 0.8), {3.7, 3.7, 2.1}));
    }
    parts.push_back(part(M::BanyanLeaves, all_of(std::move(leaves))));
    return {std::move(parts), 10.0, h + 5.5, h};
}

Piece flowering_tree(Random& random, const Draw& draw) {
    const double turn = draw.turn, tall = draw.tall;
    const double h = 14.0 * tall;
    return {{stem(M::Bark, 0.0, h),
             part(M::Bark, rod({0.0, 0.0, h - 4.0}, around(turn, 2.6, h), 0.95, 0.9)),
             part(M::Blossom, crown(random, {0.0, 0.0, h + 0.8}, {4.0, 4.0, 2.4}, 6, 2.0))},
            8.0,
            h + 6.0};
}

Piece cecropia(Random& random, const Draw& draw) {
    const double turn = draw.turn, tall = draw.tall;
    const double h = 11.0 * tall;
    // A few flat tufts on boughs that rise from one place.
    std::vector<Part> parts{stem(M::PaleBark, 0.0, h)};
    std::vector<Solid> leaves{ellipsoid({0.0, 0.0, h + 0.8}, {2.3, 2.3, 1.25})};
    for (int i = 0; i < 4; ++i) {
        const Vec3 tip = around(turn + kTurn * (i + random.uniform(-0.15, 0.15)) / 4.0, 3.2,
                                h - random.uniform(0.0, 1.8));
        parts.push_back(part(M::PaleBark, rod({0.0, 0.0, tip.z - 1.8}, tip, 0.9, 0.85)));
        leaves.push_back(ellipsoid(tip + Vec3{0.0, 0.0, 0.7}, {2.1, 2.1, 1.2}));
    }
    parts.push_back(part(M::CecropiaLeaves, all_of(std::move(leaves))));
    return {std::move(parts), 6.5, h + 3.0};
}

Piece beech(Random& random, const Draw& draw) {
    const double tall = draw.tall;
    const double h = 9.0 * tall;
    return {{part(M::PaleBark, turned(1.4, [h](double z) { return z > h ? -1.0 : z < 0.5 ? 1.4 : 1.15; }), true),
             inner_stem(M::PaleBark, h - 1.0, h + 3.5),
             part(M::BeechLeaves, crown(random, {0.0, 0.0, h + 1.5}, {4.0, 4.0, 5.2}, 6, 2.3))},
            8.0,
            h + 12.0,
            h};
}

Piece poplar(Random& random, const Draw& draw) {
    const double tall = draw.tall;
    const double h = 17.0 * tall;
    return {{stem(M::Bark, 0.0, 0.2 * h), inner_stem(M::Bark, 0.2 * h - 1.2, 0.8 * h),
             part(M::PoplarLeaves, plumes(random, 1.8, h, 2.2, [h](double z) {
                 const double t = (z - 1.8) / (h - 1.8);
                 return 2.2 * std::pow(std::sin(kTurn / 2.0 * std::pow(t, 0.7)), 0.55);
             }, {.length = 3.4, .thick = 0.6, .heart = 0.4, .apart = 0.9}))},
            4.0,
            h + 2.0};
}

Piece pine(Random& random, const Draw& draw) {
    const double turn = draw.turn, tall = draw.tall;
    const double h = 15.0 * tall;
    // Some nearly straight, some leaning or winding.
    const double lean = h * 0.2 * std::pow(random.unit(), 1.5);
    const double sway = random.uniform(0.0, 1.3);
    const Path path = bent(h, random.uniform(0.0, kTurn), lean, 1.0, sway, 1.6);
    std::vector<Part> parts{bent_stem(M::Bark, h, path)};
    std::vector<Solid> leaves{ellipsoid(path(h) + Vec3{0.0, 0.0, h + 0.6}, {2.9, 2.9, 1.7})};
    for (int i = 0; i < 4; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.25, 0.25)) / 4.0;
        const double out = random.uniform(2.0, 3.0);
        const double z = h - random.uniform(0.5, 4.5);
        const Vec3 tip = path(z) + around(a, out, z);
        parts.push_back(part(M::Bark, rod(path(z - 0.8) + Vec3{0.0, 0.0, z - 0.8}, tip, 0.9, 0.85)));
        leaves.push_back(ellipsoid(tip + Vec3{0.0, 0.0, 0.5}, {2.3, 2.3, 1.3}));
    }
    parts.push_back(part(M::PineNeedles, all_of(std::move(leaves))));
    return {std::move(parts), 6.5 + std::hypot(lean, sway), h + 3.5};
}

Piece larch(Random& random, const Draw& draw) {
    const double size = draw.size, tall = draw.tall;
    const double h = 15.0 * tall;
    return {{stem(M::Bark, 0.0, 0.5 * h), inner_stem(M::Bark, 0.5 * h - 1.2, 0.72 * h),
             part(M::LarchNeedles, conifer(random, 3.0, h - 1.0, 3.3 * size,
                                           {.apart = 1.3, .boughs = 8.0, .droop = 0.2, .heart = 0.36}))},
            5.0,
            h + 2.0};
}

Piece oak(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const double h = 6.5 * size;
    // Short and crooked, under thick boughs that part low.
    const double lean = h * random.uniform(0.0, 0.22);
    const double sway = random.uniform(0.4, 1.0);
    const Path path = bent(h, random.uniform(0.0, kTurn), lean, 1.0, sway);
    const Vec3 top = path(h);
    std::vector<Part> parts{part(M::Bark, turned_along(path, std::hypot(lean, sway), 1.7, [h](double z) {
                                     return z > h ? -1.0 : z < 0.5 ? 1.7 : 1.35 - 0.2 * z / h;
                                 }), true)};
    for (int i = 0; i < 3; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.2, 0.2)) / 3.0;
        const double z = h * random.uniform(0.35, 0.6);
        parts.push_back(part(M::Bark, rod(path(z) + Vec3{0.0, 0.0, z},
                                          top + around(a, random.uniform(3.0, 3.8), h + random.uniform(0.2, 0.8)),
                                          1.05, 0.95)));
    }
    parts.push_back(part(M::Leaves, crown(random, top + Vec3{0.0, 0.0, h + 2.2}, {4.6, 4.6, 3.4}, 7, 2.4)));
    return {std::move(parts), 9.0 + lean, h + 8.0, h, path};
}

Piece birch(Random& random, const Draw& draw) {
    const double turn = draw.turn, tall = draw.tall;
    const double h = 11.0 * tall, low = 0.36 * h, high = h + 2.4;
    std::vector<Part> parts{stem(M::PaleBark, 0.0, h - 1.0)};
    // Thin boughs that rise to where the twigs hang from.
    for (int i = 0; i < 5; ++i) {
        const double a = turn + 2.39996 * i, z = h * (0.4 + 0.1 * i), out = 1.9 - 0.2 * i;
        parts.push_back(part(M::PaleBark, rod({0.0, 0.0, z}, around(a, out, z + 1.4 * out), 0.36, 0.28)));
    }
    parts.push_back(part(M::BirchLeaves, plumes(random, low, high, 2.9, [=](double z) {
        const double t = (z - low) / (high - low);
        return 2.9 * std::pow(std::sin(kTurn / 2.0 * std::pow(t, 0.9)), 0.6) * (0.92 + 0.18 * std::sin(2.1 * z + turn));
    }, {.length = 1.7, .thick = 0.8, .hang = true, .heart = 0.3, .apart = 1.1})));
    return {std::move(parts), 5.0, h + 4.0};
}

Piece spruce(Random& random, const Draw& draw) {
    const double size = draw.size, tall = draw.tall;
    const double h = 17.0 * tall;
    Part needles = part(M::Needles, conifer(random, 1.5, h - 0.8, 4.8 * size));
    if (draw.kind == PieceKind::SnowySpruce) {
        needles.cap = M::Snow;
        needles.cap_where = drifts(random, h);
    }
    return {{stem(M::Bark, 0.0, 0.5 * h), inner_stem(M::Bark, 0.5 * h - 1.2, 0.75 * h), std::move(needles)},
            7.0,
            h + 2.0};
}

Piece acacia(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const double h = 6.5 * size;
    // Three stems, one up to where they part, which lean together.
    const double lean = h * random.uniform(0.05, 0.35);
    const Path path = bent(h, random.uniform(0.0, kTurn), lean);
    const double fork = h * random.uniform(0.15, 0.4);
    const Vec3 top = path(h);
    std::vector<Part> parts;
    std::vector<Solid> leaves;
    for (int i = 0; i < 3; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.15, 0.15)) / 3.0;
        const double z = h + random.uniform(-0.7, 0.7);
        const Vec3 out = around(a, 2.8, 0.0);
        parts.push_back(bent_stem(M::Bark, z, [=](double at) {
            return path(at) + out * std::clamp((at - fork) / (z - fork), 0.0, 1.0);
        }, true));
        leaves.push_back(ellipsoid(top + around(a, 3.2, z + 0.7), {4.2, 4.2, 1.35}));
    }
    parts.push_back(part(M::DryLeaves, all_of(std::move(leaves))));
    return {std::move(parts), 9.0 + lean, h + 4.0, h, path};
}

Piece baobab(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const double h = 9.0 * size;
    std::vector<Part> parts{part(M::PaleBark, turned(2.7, [h](double z) {
                                     return z > h ? -1.0 : 2.7 - 0.9 * std::max(0.0, z / h - 0.5) * 2.0;
                                 }), true)};
    for (int i = 0; i < 6; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.2, 0.2)) / 6.0;
        const Vec3 tip = around(a, random.uniform(3.6, 4.8), h + random.uniform(1.4, 2.8));
        parts.push_back(part(M::PaleBark, rod({0.0, 0.0, h - 1.0}, tip, 1.1, 0.9)));
        parts.push_back(part(M::BaobabLeaves, ellipsoid(tip + Vec3{0.0, 0.0, 0.5}, {1.9, 1.9, 1.2})));
    }
    return {std::move(parts), 8.0, h + 6.0, h};
}

Piece olive(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const double h = 4.3 * size;
    // Thick for its height, and twisted.
    const double lean = h * random.uniform(0.05, 0.25);
    const double sway = random.uniform(0.3, 0.6);
    const Path path = bent(h, random.uniform(0.0, kTurn), lean, 1.0, sway);
    const Vec3 top = path(h);
    std::vector<Part> parts{part(M::Bark, turned_along(path, std::hypot(lean, sway), 1.6, [h](double z) {
                                     return z > h ? -1.0 : z < 0.5 ? 1.6 : 1.15;
                                 }), true)};
    std::vector<Solid> leaves{ellipsoid(top + Vec3{0.0, 0.0, h + 1.7}, {2.7, 2.7, 1.8})};
    for (int i = 0; i < 3; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.2, 0.2)) / 3.0;
        const Vec3 tip = top + around(a, random.uniform(2.4, 3.1), h + random.uniform(0.3, 1.5));
        const double z = 0.4 * h;
        parts.push_back(part(M::Bark, rod(path(z) + Vec3{0.0, 0.0, z}, tip, 0.95, 0.9)));
        leaves.push_back(ellipsoid(tip + Vec3{0.0, 0.0, 0.5}, {2.1, 2.1, 1.4}));
    }
    parts.push_back(part(M::OliveLeaves, all_of(std::move(leaves))));
    return {std::move(parts), 5.8 + lean, h + 4.0, h, path};
}

Piece cypress(Random& random, const Draw& draw) {
    const double tall = draw.tall;
    const double h = 14.0 * tall;
    return {{stem(M::Bark, 0.0, 1.0), inner_stem(M::Bark, 0.9, 0.7 * h),
             part(M::CypressNeedles, plumes(random, 0.5, h, 1.9, [h](double z) {
                 const double t = (z - 0.5) / (h - 0.5);
                 // Widest low, and drawn out to its point.
                 return 1.9 * std::pow(std::sin(kTurn / 2.0 * std::pow(t, 0.5)), 0.7);
             }, {.length = 3.0, .thick = 0.5, .heart = 0.6}))},
            4.0,
            h + 2.0};
}

Piece stone_pine(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn, tall = draw.tall;
    const double h = 11.0 * tall;
    const double lean = h * random.uniform(0.0, 0.15);
    const double sway = random.uniform(0.2, 0.8);
    const Path path = bent(h, random.uniform(0.0, kTurn), lean, 1.0, sway);
    const Vec3 top = path(h);
    const double wide = 5.4 * size;
    std::vector<Part> parts{bent_stem(M::Bark, h, path)};
    // The ribs of the parasol.
    for (int i = 0; i < 5; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.2, 0.2)) / 5.0;
        const double z = h - random.uniform(2.6, 3.6);
        parts.push_back(part(M::Bark, rod(path(z) + Vec3{0.0, 0.0, z}, top + around(a, 0.62 * wide, h + 0.4), 0.95, 0.85)));
    }
    // A dome, flat from under.
    const Solid dome = ellipsoid(top + Vec3{0.0, 0.0, h}, {wide, wide, 3.6});
    parts.push_back(part(M::StonePineNeedles, Solid([dome = dome.field, h](const Vec3& p) { return std::min(dome(p), p.z - h); },
                                                    dome.low, dome.high)));
    return {std::move(parts), wide + lean + sway + 1.0, h + 5.0, h, path};
}

Piece sequoia(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const double h = 32.0 * size;
    std::vector<Part> parts{part(M::Bark, turned(3.3, [h](double z) {
                                     return z > 0.8 * h ? -1.0 : 2.4 - 1.3 * z / h + 0.9 * std::max(0.0, 1.0 - z / 2.5);
                                 }), true),
                            inner_stem(M::Bark, 0.8 * h - 1.0, 0.9 * h)};
    // Some boughs under the crown, each with its tuft.
    parts.push_back(part(M::SequoiaNeedles, conifer(random, 0.45 * h, h - 0.5, 4.9, {.apart = 1.4, .droop = 0.3, .heart = 0.5})));
    std::vector<Solid> leaves;
    for (int i = 0; i < 3; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.25, 0.25)) / 3.0;
        const double z = h * random.uniform(0.33, 0.45);
        const Vec3 tip = around(a, random.uniform(3.6, 4.6), z + 1.2);
        parts.push_back(part(M::Bark, rod({0.0, 0.0, z}, tip, 1.0, 0.9)));
        leaves.push_back(ellipsoid(tip + Vec3{0.0, 0.0, 0.4}, {2.2, 2.2, 1.5}));
    }
    parts.push_back(part(M::SequoiaNeedles, all_of(std::move(leaves))));
    return {std::move(parts), 8.0, h + 2.0, 0.5 * h};
}

Piece dragon_tree(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const double h = 3.6 * size;
    const double wide = 4.8 * size;
    std::vector<Part> parts{part(M::PaleBark, turned(1.9, [h](double z) {
                                     return z > h ? -1.0 : z < 0.5 ? 1.9 : 1.5;
                                 }), true)};
    for (int i = 0; i < 6; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.15, 0.15)) / 6.0;
        parts.push_back(part(M::PaleBark, rod({0.0, 0.0, h - 0.8}, around(a, 0.72 * wide, h + 2.7), 1.0, 0.85)));
    }
    const Solid dome = ellipsoid({0.0, 0.0, h + 2.4}, {wide, wide, 3.2});
    parts.push_back(part(M::DragonTreeLeaves, Solid([dome = dome.field, h](const Vec3& p) {
        return std::min(dome(p), p.z - h - 2.4);
    }, dome.low, dome.high)));
    return {std::move(parts), wide + 1.0, h + 6.0, h + 2.4};
}

Piece willow(Random& random, const Draw& draw) {
    const double size = draw.size, turn = draw.turn;
    const double h = 6.5 * size;
    const double lean = h * random.uniform(0.0, 0.2);
    const Path path = bent(h, random.uniform(0.0, kTurn), lean, 1.5);
    const Vec3 top = path(h);
    std::vector<Part> parts{part(M::Bark, turned_along(path, lean, 1.7, [h](double z) {
                                     return z > h ? -1.0 : z < 0.5 ? 1.7 : 1.3;
                                 }), true)};
    for (int i = 0; i < 3; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.2, 0.2)) / 3.0;
        parts.push_back(part(M::Bark, rod(path(0.5 * h) + Vec3{0.0, 0.0, 0.5 * h}, top + around(a, 3.0, h + 0.8),
                                          1.05, 0.95)));
    }
    // A dome, and from its rim curtains that hang low, with gaps
    // between them.
    std::vector<Solid> leaves{ellipsoid(top + Vec3{0.0, 0.0, h + 1.2}, {5.2, 5.2, 3.0})};
    for (int i = 0; i < 9; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.2, 0.2)) / 9.0;
        const Vec3 rim = top + around(a, random.uniform(3.9, 4.7), 0.0);
        leaves.push_back(rod(rim + Vec3{0.0, 0.0, h + 1.0}, rim + Vec3{0.0, 0.0, h * random.uniform(0.3, 0.65)},
                             1.3, 1.15));
    }
    parts.push_back(part(M::WillowLeaves, all_of(std::move(leaves))));
    return {std::move(parts), 6.2 + lean, h + 5.0, h, path};
}

Piece mangrove(Random& random, const Draw& draw) {
    const double turn = draw.turn, tall = draw.tall;
    const double h = 6.5 * tall;
    // No trunk down to the ground: roots that rise from around it, more
    // and more to the middle, up to where they meet.
    const double meet = 3.2;
    std::vector<Part> parts{stem(M::Bark, meet - 0.6, h)};
    for (int i = 0; i < 5; ++i) {
        const double a = turn + kTurn * (i + random.uniform(-0.15, 0.15)) / 5.0;
        const Vec3 out = around(a, random.uniform(2.3, 3.1), 0.0);
        parts.push_back(bent_stem(M::Bark, meet + 1.6, [=](double z) {
            return out * (1.0 - std::pow(std::clamp(z / meet, 0.0, 1.0), 1.3));
        }, true));
    }
    parts.push_back(part(M::MangroveLeaves, crown(random, {0.0, 0.0, h + 0.6}, {3.4, 3.4, 2.0}, 5, 1.8)));
    return {std::move(parts), 6.5, h + 4.5, h};
}

Piece mountain_pine(Random& random, const Draw& draw) {
    const double size = draw.size;
    const double h = 2.4 * size;
    // All of it to the side the wind blows to.
    const double wind = random.uniform(0.0, kTurn);
    const Path path = bent(h, wind, 0.55 * h);
    std::vector<Part> parts{bent_stem(M::Bark, h, path)};
    std::vector<Solid> leaves{ellipsoid(path(h) + Vec3{0.0, 0.0, h + 0.3}, {2.0, 2.0, 1.1})};
    for (int i = 0; i < 3; ++i) {
        const double a = wind + 0.9 * (i - 1) + random.uniform(-0.3, 0.3);
        leaves.push_back(ellipsoid(around(a, random.uniform(2.0, 2.8), random.uniform(0.9, 1.6)), {1.7, 1.7, 1.0}));
    }
    parts.push_back(part(M::MountainPineNeedles, all_of(std::move(leaves))));
    return {std::move(parts), 5.2, h + 2.0, h, path};
}

}  // namespace sphorex::procgen::designs
