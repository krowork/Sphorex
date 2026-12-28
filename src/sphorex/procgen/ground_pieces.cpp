#include "sphorex/procgen/ground_pieces.hpp"

#include "sphorex/random.hpp"
#include "triangles_near.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <functional>
#include <numeric>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <utility>

namespace sphorex::procgen {

using surface::Biome;
using terrain::DeepMaterial;
using namespace modelling;

modelling::Piece piece_design(PieceKind kind, Random& random, std::optional<double> heading) {
    using M = DeepMaterial;
    const double size = random.uniform(0.85, 1.15);
    const double turn = random.uniform(0.0, kTurn);
    // The trees of a wood are of many ages.
    const double tall = 1.0 + 1.7 * (size - 1.0);
    switch (kind) {
        case PieceKind::GiantTree: {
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
        case PieceKind::JungleTree: {
            const double h = 13.0 * tall;
            return {{stem(M::Bark, 0.0, h),
                     part(M::JungleLeaves, crown(random, {0.0, 0.0, h}, {3.6, 3.6, 2.6}, 5, 2.3)),
                     part(M::JungleLeaves, crown(random, around(turn, 1.2, h + 3.2), {2.8, 2.8, 1.8}, 3, 1.7))},
                    8.0,
                    h + 7.0};
        }
        case PieceKind::Palm: {
            const double h = 11.0 * tall;
            // Out from the foot, then more and more upright.
            const double lean = h * random.uniform(0.04, 0.3);
            const Path path = bent(h, random.uniform(0.0, kTurn), lean, 1.8);
            return {{bent_stem(M::Bark, h, path), part(M::PalmLeaves, fronds(path(h) + Vec3{0.0, 0.0, h}, 5.4, 7, turn))},
                    6.0 + lean,
                    h + 4.0};
        }
        case PieceKind::TreeFern: {
            const double h = 3.8 * tall;
            return {{stem(M::Bark, 0.0, h), part(M::FernFronds, fronds({0.0, 0.0, h}, 4.0, 6, turn))}, 4.6, h + 4.0};
        }
        case PieceKind::Banyan: {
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
        case PieceKind::FloweringTree: {
            const double h = 14.0 * tall;
            return {{stem(M::Bark, 0.0, h),
                     part(M::Bark, rod({0.0, 0.0, h - 4.0}, around(turn, 2.6, h), 0.95, 0.9)),
                     part(M::Blossom, crown(random, {0.0, 0.0, h + 0.8}, {4.0, 4.0, 2.4}, 6, 2.0))},
                    8.0,
                    h + 6.0};
        }
        case PieceKind::Cecropia: {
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
        case PieceKind::Beech: {
            const double h = 9.0 * tall;
            return {{part(M::PaleBark, turned(1.4, [h](double z) { return z > h ? -1.0 : z < 0.5 ? 1.4 : 1.15; }), true),
                     inner_stem(M::PaleBark, h - 1.0, h + 3.5),
                     part(M::BeechLeaves, crown(random, {0.0, 0.0, h + 1.5}, {4.0, 4.0, 5.2}, 6, 2.3))},
                    8.0,
                    h + 12.0,
                    h};
        }
        case PieceKind::Poplar: {
            const double h = 17.0 * tall;
            // In coarse cells only its stem is left, of leaves over its foot:
            // the two overlap by a cell, not to part between boundaries.
            return {{stem(M::Bark, 0.0, 0.2 * h), inner_stem(M::Bark, 0.2 * h - 1.2, 0.8 * h),
                     stem(M::PoplarLeaves, 0.2 * h - 1.2, h - 1.0, true),
                     part(M::PoplarLeaves, turned(2.2, [h](double z) {
                         const double t = (z - 1.8) / (h - 1.8);
                         return t < 0.0 || t > 1.0 ? -1.0 : 2.2 * std::pow(std::sin(kTurn / 2.0 * std::pow(t, 0.7)), 0.45);
                     }))},
                    4.0,
                    h + 2.0};
        }
        case PieceKind::Pine: {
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
        case PieceKind::Larch: {
            const double h = 15.0 * tall;
            return {{stem(M::Bark, 0.0, 0.5 * h), inner_stem(M::Bark, 0.5 * h - 1.2, 0.72 * h),
                     part(M::LarchNeedles, conifer(3.0, h - 2.0, 3.3 * size, 4)),
                     stem(M::LarchNeedles, 0.5 * h, h - 1.5, true)},
                    5.0,
                    h + 2.0};
        }
        case PieceKind::Oak: {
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
        case PieceKind::Birch: {
            const double h = 11.0 * tall;
            return {{stem(M::PaleBark, 0.0, h - 1.0),
                     part(M::BirchLeaves, crown(random, {0.0, 0.0, h - 2.0}, {2.2, 2.2, 4.2}, 5, 1.4))},
                    5.0,
                    h + 4.0};
        }
        case PieceKind::Spruce:
        case PieceKind::SnowySpruce: {
            const double h = 17.0 * tall;
            Part needles = part(M::Needles, conifer(1.8, h - 2.0, 4.8 * size, 5));
            Part tip = stem(M::Needles, 0.5 * h, h - 1.5, true);
            if (kind == PieceKind::SnowySpruce) {
                needles.cap = tip.cap = M::Snow;
                needles.cap_where = tip.cap_where = drifts(random, h);
            }
            return {{stem(M::Bark, 0.0, 0.5 * h), inner_stem(M::Bark, 0.5 * h - 1.2, 0.75 * h), std::move(needles),
                     std::move(tip)},
                    7.0,
                    h + 2.0};
        }
        case PieceKind::Acacia: {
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
        case PieceKind::Baobab: {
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
        case PieceKind::Olive: {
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
        case PieceKind::Cypress: {
            const double h = 14.0 * tall;
            // Its narrow crown may fall between the corners of coarse cells:
            // there the stem of leaves is left.
            return {{stem(M::Bark, 0.0, 1.0), inner_stem(M::Bark, 0.9, 0.7 * h),
                     stem(M::CypressNeedles, 0.0, h - 1.0, true),
                     part(M::CypressNeedles, turned(2.0, [h](double z) {
                         const double t = (z - 0.6) / (h - 0.6);
                         // Widest low, and drawn out to its point.
                         return t < 0.0 || t > 1.0 ? -1.0 : 2.0 * std::pow(std::sin(kTurn / 2.0 * std::pow(t, 0.45)), 0.6);
                     }))},
                    4.0,
                    h + 2.0};
        }
        case PieceKind::StonePine: {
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
        case PieceKind::Sequoia: {
            const double h = 32.0 * size;
            std::vector<Part> parts{part(M::Bark, turned(3.3, [h](double z) {
                                             return z > 0.8 * h ? -1.0 : 2.4 - 1.3 * z / h + 0.9 * std::max(0.0, 1.0 - z / 2.5);
                                         }), true),
                                    inner_stem(M::Bark, 0.8 * h - 1.0, 0.9 * h)};
            // Some boughs under the crown, each with its tuft.
            std::vector<Solid> leaves{conifer(0.45 * h, h - 1.0, 4.9, 5)};
            for (int i = 0; i < 3; ++i) {
                const double a = turn + kTurn * (i + random.uniform(-0.25, 0.25)) / 3.0;
                const double z = h * random.uniform(0.33, 0.45);
                const Vec3 tip = around(a, random.uniform(3.6, 4.6), z + 1.2);
                parts.push_back(part(M::Bark, rod({0.0, 0.0, z}, tip, 1.0, 0.9)));
                leaves.push_back(ellipsoid(tip + Vec3{0.0, 0.0, 0.4}, {2.2, 2.2, 1.5}));
            }
            parts.push_back(part(M::SequoiaNeedles, all_of(std::move(leaves))));
            parts.push_back(stem(M::SequoiaNeedles, 0.6 * h, h - 0.5, true));
            return {std::move(parts), 8.0, h + 2.0, 0.5 * h};
        }
        case PieceKind::DragonTree: {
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
        case PieceKind::Willow: {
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
        case PieceKind::Mangrove: {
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
        case PieceKind::MountainPine: {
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
        case PieceKind::Bush:
            return {{part(M::BushLeaves, crown(random, {0.0, 0.0, 0.5}, {1.5 * size, 1.5 * size, 1.5}, 3, 0.9), true)},
                    4.0,
                    3.5};
        case PieceKind::DryBush:
            return {{part(M::DryLeaves, ellipsoid({0.0, 0.0, 0.0}, {1.25 * size, 1.25 * size, 1.4}), true)}, 3.0, 2.5};
        case PieceKind::DwarfShrub:
            return {{part(M::Shrub, all_of({ellipsoid({0.0, 0.0, 0.0}, {1.3, 1.3, 1.1}),
                                            ellipsoid(around(turn, 1.5, 0.0), {1.3, 1.3, 1.1})}), true)},
                    4.0,
                    2.0};
        case PieceKind::Hedge: {
            const double a = heading.value_or(turn);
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
        case PieceKind::Log: {
            const Vec3 half = around(turn, 3.6 * size, 0.0);
            return {{part(M::Bark, rod(half * -1.0 + Vec3{0.0, 0.0, 0.3}, half + Vec3{0.0, 0.0, 0.3}, 1.1, 0.95), true,
                          M::Moss, 0.5)},
                    6.0,
                    2.5};
        }
        case PieceKind::Saguaro: {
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
        case PieceKind::BarrelCactus:
            return {{stem(M::Cactus, 0.0, 0.95, true)}, 2.0, 2.5};
        case PieceKind::TermiteMound: {
            const double h = 4.2 * size;
            return {{part(M::Clay, all_of({turned(1.7, [h](double z) { return z > h ? -1.0 : 1.7 * (1.0 - 0.9 * z / h); }),
                                           ellipsoid(around(turn, 1.1, 0.0), {1.0, 1.0, 0.55 * h})}), true)},
                    3.0,
                    h + 1.0};
        }
        case PieceKind::Boulder:
        case PieceKind::MossyBoulder:
        case PieceKind::SnowyBoulder: {
            const std::optional<M> cap = kind == PieceKind::MossyBoulder   ? std::optional(M::Moss)
                                         : kind == PieceKind::SnowyBoulder ? std::optional(M::Snow)
                                                                           : std::nullopt;
            const double r = 2.3 * size;
            const Vec3 beside = around(turn, 1.7 * r, 0.0);
            return {{part(M::Rock, all_of({stone(random, {0.0, 0.0, 0.4}, {1.2 * r, r, 0.95 * r}),
                                           stone(random, beside, {0.6 * r, 0.6 * r, 0.6 * r})}), true, cap,
                          kind == PieceKind::MossyBoulder ? 0.6 : 1.0)},
                    4.0 * r,
                    3.0 * r};
        }
        case PieceKind::StandingStones: {
            std::vector<Solid> stones;
            for (int i = 0; i < 4; ++i) {
                const double a = turn + kTurn * i / 4.0;
                const double h = random.uniform(2.5, 5.5) * size;
                stones.push_back(stone(random, around(a, 2.4, 0.4 * h), {1.4, 1.4, 0.6 * h}));
            }
            return {{part(M::Rock, all_of(std::move(stones)), true)}, 6.0, 8.0};
        }
        case PieceKind::SandstoneArch: {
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
        case PieceKind::SandstoneSpire: {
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
        case PieceKind::IceBlocks: {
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
    }
    throw std::invalid_argument("piece_design: not one of the library's kinds");
}

bool sheds_leaves(PieceKind kind) noexcept {
    switch (kind) {
        case PieceKind::Oak:
        case PieceKind::Beech:
        case PieceKind::Birch:
        case PieceKind::Poplar:
        case PieceKind::Willow:
        case PieceKind::Larch: return true;
        default: return false;
    }
}

namespace {

/// The boughs of a tree without leaves: how many, from where to where on the
/// trunk they leave it, how far out they go and how much they rise for each
/// metre out.
struct Boughs {
    int count = 0;
    double from = 0.0, to = 0.0, out = 0.0, rise = 1.0;
};

/// Puts on a tree its wood up to `top` and its boughs, round a trunk that
/// follows `path` (none: straight up) up to `trunk`.
void add_boughs(std::vector<Part>& parts, DeepMaterial wood, const Path& path, double trunk, double top,
                const Boughs& boughs, Random& random) {
    const auto along = [path, trunk](double z) { return path ? path(std::min(z, trunk)) : Vec3{}; };
    // Stems that bend, from a corner of the grid to the next: thin, and never
    // apart from the trunk they leave.
    parts.push_back(bent_stem(wood, top, along));
    const double turn = random.uniform(0.0, kTurn);
    for (int i = 0; i < boughs.count; ++i) {
        // Round the trunk by the golden angle, the higher the shorter.
        const double a = turn + 2.39996 * i + random.uniform(-0.3, 0.3);
        const double t = (i + random.uniform(0.0, 0.8)) / boughs.count;
        const double z0 = boughs.from + (boughs.to - boughs.from) * t;
        const double reach = boughs.out * (1.0 - 0.45 * t) * random.uniform(0.85, 1.1);
        const double z1 = z0 + reach * boughs.rise;
        parts.push_back(bent_stem(wood, z1, [=](double z) {
            const double on = std::clamp((z - z0) / (z1 - z0), 0.0, 1.0);
            const Vec3 side = around(a, reach * on, 0.0), from = along(std::min(z, z0));
            return Vec3{from.x + side.x, from.y + side.y, 0.0};
        }, true));
    }
}

/// What the ages of a kind are made of.
struct Species {
    DeepMaterial wood, leaves;
    double height;       ///< of a mature one, to the top of its crown (m)
    double wide;         ///< the radius of its crown (m)
    bool cones = false;  ///< the young are pointed cones
};
Species species_of(PieceKind kind) {
    using M = DeepMaterial;
    switch (kind) {
        case PieceKind::Oak: return {M::Bark, M::Leaves, 12.0, 5.9};
        case PieceKind::Beech: return {M::PaleBark, M::BeechLeaves, 16.0, 5.2};
        case PieceKind::Birch: return {M::PaleBark, M::BirchLeaves, 13.0, 3.1};
        case PieceKind::Pine: return {M::Bark, M::PineNeedles, 17.0, 4.5, true};
        case PieceKind::Spruce:
        case PieceKind::SnowySpruce: return {M::Bark, M::Needles, 17.0, 4.8, true};
        default: throw std::invalid_argument("aged_design: a kind without ages");
    }
}

/// Leaves from near the ground on a stem hidden in them.
modelling::Piece sapling(const Species& of, Random& random, bool bare) {
    const double h = random.uniform(2.6, 4.2);
    if (bare) {
        modelling::Piece out{{}, 3.0, h + 2.0};
        add_boughs(out.parts, of.wood, {}, h, h - 0.6, {2, 0.3 * h, 0.6 * h, 1.2, 1.3}, random);
        return out;
    }
    std::vector<Part> parts{stem(of.wood, 0.0, 1.0)};
    if (of.cones) {
        parts.push_back(part(of.leaves, conifer(0.4, h, 2.1, 2)));
    } else {
        parts.push_back(part(of.leaves, ellipsoid({0.0, 0.0, 0.62 * h}, {1.5, 1.5, 0.42 * h})));
    }
    // Whatever falls between the corners, this is left. It overlaps the wood,
    // which keeps its cells, not to part from it between boundaries.
    // In coarser cells it is one column, without a point as wide as they are.
    Part tip = inner_stem(of.leaves, 0.05, h - 0.9);
    tip.pointed = true;
    parts.push_back(std::move(tip));
    parts.push_back(stem(of.leaves, 0.0, h - 0.9));
    return {std::move(parts), 3.0, h + 2.0};
}

/// Narrow, pointed and in leaf from low on: not yet the crown of its kind.
modelling::Piece young(const Species& of, Random& random, bool bare) {
    const double h = of.height * random.uniform(0.48, 0.7);
    const double wide = of.cones ? 0.6 * of.wide : std::max(1.9, 0.45 * of.wide);
    if (bare) {
        modelling::Piece out{{}, wide + 2.0, h + 2.0};
        add_boughs(out.parts, of.wood, {}, h, h - 1.2, {4, 0.3 * h, 0.7 * h, wide, 1.5}, random);
        return out;
    }
    std::vector<Part> parts{stem(of.wood, 0.0, 0.45 * h), inner_stem(of.wood, 0.45 * h - 1.2, 0.7 * h)};
    if (of.cones) {
        parts.push_back(part(of.leaves, conifer(1.3, h - 1.0, wide, 4)));
    } else {
        // An egg, widest under its middle.
        const double low = 0.24 * h;
        parts.push_back(part(of.leaves, turned(wide, [=](double z) {
            const double t = (z - low) / (h - low);
            return t < 0.0 || t > 1.0 ? -1.0 : wide * std::pow(std::sin(kTurn / 2.0 * std::pow(t, 0.75)), 0.6);
        })));
    }
    parts.push_back(stem(of.leaves, 0.45 * h - 1.2, h - 0.9, true));
    return {std::move(parts), wide + 1.5, h + 2.0};
}

/// A bough without leaves that sticks out of the crown.
Part dead_bough(DeepMaterial wood, const Path& path, double z0, double angle, double out) {
    const double z1 = z0 + 1.2 * out;
    return bent_stem(wood, z1, [=](double z) {
        const double on = std::clamp((z - z0) / (z1 - z0), 0.0, 1.0);
        const Vec3 side = around(angle, out * on, 0.0), from = path(std::min(z, z0));
        return Vec3{from.x + side.x, from.y + side.y, 0.0};
    }, true);
}

/// A broad-leaved tree or a pine past its prime: a thick trunk that parts into
/// boughs, each with a tuft of leaves of its own, but one that is dead.
modelling::Piece old_in_tufts(PieceKind kind, const Species& of, Random& random, bool bare) {
    struct Shape {
        double trunk, thick;           ///< its height and its radius
        double out, tuft, tall;        ///< how far out the tufts are, their radius and half their height
        double low, high;              ///< from where to where over the trunk's top
        int tufts;
    };
    const Shape s = kind == PieceKind::Oak     ? Shape{8.0, 1.9, 4.6, 2.9, 2.2, 0.0, 3.6, 6}
                    : kind == PieceKind::Beech ? Shape{12.0, 1.7, 3.8, 2.7, 2.5, -2.5, 3.6, 6}
                    : kind == PieceKind::Birch ? Shape{13.0, 0.0, 2.3, 1.9, 2.0, -5.0, 0.6, 5}
                                               : Shape{16.0, 1.4, 3.6, 2.6, 1.3, -2.2, 0.6, 6};
    const double h = s.trunk * random.uniform(0.92, 1.12);
    const double lean = h * random.uniform(0.02, 0.12), sway = random.uniform(0.3, 0.9);
    const Path path = bent(h, random.uniform(0.0, kTurn), lean, 1.0, sway);
    const double reach = std::min(14.0, s.out + s.tuft + 1.8 + lean + sway), height = h + s.high + s.tall + 5.0;
    std::vector<Part> parts;
    if (s.thick > 0.0) {
        parts.push_back(part(of.wood, turned_along(path, std::hypot(lean, sway), s.thick + 0.4, [=](double z) {
                                 return z > h ? -1.0 : z < 0.7 ? s.thick + 0.4 : s.thick - 0.35 * z / h;
                             }), true));
    }
    if (bare) {
        add_boughs(parts, of.wood, path, h, h + 2.0,
                   {s.tufts + 1, 0.45 * h, h, s.out + 0.8, 1.15}, random);
        return {std::move(parts), reach, height, h, path};
    }
    parts.push_back(bent_stem(of.wood, h, path));
    const double turn = random.uniform(0.0, kTurn);
    const auto at = [&](double z) { return path(std::min(z, h)) + Vec3{0.0, 0.0, z}; };
    std::vector<Solid> leaves{ellipsoid(at(h + s.high), {s.tuft, s.tuft, s.tall})};
    for (int i = 0; i < s.tufts; ++i) {
        const double a = turn + 2.39996 * i + random.uniform(-0.25, 0.25);
        const double z = h + s.low + (s.high - s.low) * (i + random.unit()) / s.tufts;
        const double from = std::min(h, z) - random.uniform(1.6, 2.6);
        if (i == 1) {  // the dead one, in the gap it leaves
            parts.push_back(dead_bough(of.wood, path, from, a, s.out));
            continue;
        }
        const Vec3 tip = at(h) + around(a, s.out * random.uniform(0.8, 1.1), z - h);
        parts.push_back(part(of.wood, rod(at(from), tip, 0.95, 0.9)));
        const double size = random.uniform(0.85, 1.12);
        leaves.push_back(ellipsoid(tip + Vec3{0.0, 0.0, 0.5}, {s.tuft * size, s.tuft * size, s.tall * size}));
    }
    parts.push_back(part(of.leaves, all_of(std::move(leaves))));
    return {std::move(parts), reach, height, h, path};
}

/// A spruce past its prime: bare low down, its cones thinned out, and a dry
/// top over them.
modelling::Piece old_spruce(const Species& of, Random& random) {
    const double h = of.height * random.uniform(1.1, 1.3);
    const double gap = h * random.uniform(0.5, 0.62);
    const Path straight = [](double) { return Vec3{}; };
    std::vector<Part> parts{part(of.wood, turned(1.7, [=](double z) {
                                return z > 0.3 * h ? -1.0 : z < 0.7 ? 1.7 : 1.4;
                            }), true)};
    // Coarser cells are as wide as the trunk: there it ends in the needles.
    Part dry = inner_stem(of.wood, 0.05, h);
    dry.pointed = true;
    parts.push_back(std::move(dry));
    parts.push_back(stem(of.leaves, 0.27 * h, 0.92 * h));
    for (const double z : {0.13, 0.2}) {
        parts.push_back(dead_bough(of.wood, straight, z * h, random.uniform(0.0, kTurn), random.uniform(1.8, 2.8)));
    }
    parts.push_back(part(of.leaves, all_of({conifer(0.27 * h, gap, 1.15 * of.wide, 2),
                                            conifer(gap + 0.5, 0.92 * h, 0.72 * of.wide, 3)})));
    return {std::move(parts), 8.0, h + 2.0, 0.3 * h};
}

/// What stands of a dead one: the trunk, broken off, and the stubs of some
/// boughs.
modelling::Piece dead(const Species& of, Random& random) {
    const double h = of.height * random.uniform(0.45, 0.8);
    const double lean = h * random.uniform(0.0, 0.1);
    const Path path = bent(h, random.uniform(0.0, kTurn), lean);
    const double out = of.cones ? 1.6 : 0.55 * of.wide;
    modelling::Piece piece{{}, out + lean + 2.0, h + 3.0, h, path};
    add_boughs(piece.parts, of.wood, path, h, h, {of.cones ? 5 : 4, 0.35 * h, 0.8 * h, out, 1.2}, random);
    return piece;
}

modelling::Piece stump(const Species& of, Random& random) {
    const double h = random.uniform(1.0, 2.0);
    return {{part(of.wood, turned(1.6, [h](double z) { return z > h ? -1.0 : 1.6 - 0.25 * z; }), true, DeepMaterial::Moss, 0.8),
             stem(of.wood, 0.0, h)},
            2.5,
            h + 1.0};
}

}  // namespace

modelling::Piece bare_design(PieceKind kind, Random& random) {
    if (!sheds_leaves(kind)) throw std::invalid_argument("bare_design: a kind that does not shed its leaves");
    modelling::Piece out = piece_design(kind, random);
    // Its trunk is its first part; that of a poplar and of a larch is hidden
    // in the leaves from low on.
    const DeepMaterial wood = out.parts.front().material;
    out.parts.resize(1);
    Boughs boughs{};
    double top = out.trunk;  // of the wood (m)
    switch (kind) {
        case PieceKind::Oak: boughs = {7, 0.4 * top, 1.1 * top, 4.2, 1.15}; top += 3.5; break;
        case PieceKind::Willow: boughs = {7, 0.4 * top, 1.0 * top, 4.0, 1.1}; top += 2.0; break;
        case PieceKind::Beech: boughs = {8, 0.55 * top, 1.3 * top, 3.2, 1.5}; top += 5.0; break;
        case PieceKind::Birch: top = out.height - 2.5; boughs = {4, 0.4 * top, 0.8 * top, 2.6, 1.15}; break;
        case PieceKind::Poplar: top = out.height - 3.0; boughs = {7, 0.2 * top, 0.75 * top, 1.3, 3.0}; break;
        default: top = out.height - 3.5; boughs = {8, 0.25 * top, 0.85 * top, 2.0, 1.1}; break;
    }
    add_boughs(out.parts, wood, out.path, out.trunk, top, boughs, random);
    return out;
}

bool has_ages(PieceKind kind) noexcept {
    switch (kind) {
        case PieceKind::Oak:
        case PieceKind::Beech:
        case PieceKind::Birch:
        case PieceKind::Spruce:
        case PieceKind::SnowySpruce:
        case PieceKind::Pine: return true;
        default: return false;
    }
}

modelling::Piece aged_design(PieceKind kind, TreeAge age, Random& random, bool bare) {
    const Species of = species_of(kind);
    if (bare && !sheds_leaves(kind)) throw std::invalid_argument("aged_design: a kind that does not shed its leaves");
    modelling::Piece out;
    switch (age) {
        case TreeAge::Sapling: out = sapling(of, random, bare); break;
        case TreeAge::Young: out = young(of, random, bare); break;
        case TreeAge::Mature: return bare ? bare_design(kind, random) : piece_design(kind, random);
        case TreeAge::Old: out = of.leaves == DeepMaterial::Needles ? old_spruce(of, random) : old_in_tufts(kind, of, random, bare); break;
        case TreeAge::Dead: return dead(of, random);
        case TreeAge::Stump: return stump(of, random);
    }
    if (kind == PieceKind::SnowySpruce) {
        const Field snow = drifts(random, out.height);
        for (Part& p : out.parts) {
            if (p.material != of.leaves) continue;
            p.cap = DeepMaterial::Snow;
            p.cap_where = snow;
        }
    }
    return out;
}

const char* to_string(TreeAge age) {
    switch (age) {
        case TreeAge::Sapling: return "sapling";
        case TreeAge::Young: return "young";
        case TreeAge::Mature: return "mature";
        case TreeAge::Old: return "old";
        case TreeAge::Dead: return "dead";
        case TreeAge::Stump: return "stump";
    }
    return "unknown";
}

namespace {

/// The corners of a cell within a solid, by bit, to its shape, if one holds
/// what lies between them.
std::optional<CellShape> shape_between(unsigned bottom, unsigned top) {
    if (bottom == 7) return top_shape(7u & ~top);
    if (top == 7) return shape_collapsing(7u & ~bottom, false);
    return std::nullopt;
}

}  // namespace

const char* to_string(PieceKind kind) {
    switch (kind) {
        case PieceKind::GiantTree: return "giant tree";
        case PieceKind::JungleTree: return "jungle tree";
        case PieceKind::Palm: return "palm";
        case PieceKind::Oak: return "oak";
        case PieceKind::Birch: return "birch";
        case PieceKind::Spruce: return "spruce";
        case PieceKind::SnowySpruce: return "snowy spruce";
        case PieceKind::Acacia: return "acacia";
        case PieceKind::Baobab: return "baobab";
        case PieceKind::Bush: return "bush";
        case PieceKind::DryBush: return "dry bush";
        case PieceKind::DwarfShrub: return "dwarf shrub";
        case PieceKind::Log: return "log";
        case PieceKind::Saguaro: return "saguaro";
        case PieceKind::BarrelCactus: return "barrel cactus";
        case PieceKind::TermiteMound: return "termite mound";
        case PieceKind::Boulder: return "boulder";
        case PieceKind::MossyBoulder: return "mossy boulder";
        case PieceKind::SnowyBoulder: return "snowy boulder";
        case PieceKind::StandingStones: return "standing stones";
        case PieceKind::SandstoneArch: return "sandstone arch";
        case PieceKind::SandstoneSpire: return "sandstone spire";
        case PieceKind::IceBlocks: return "ice blocks";
        case PieceKind::Banyan: return "banyan";
        case PieceKind::FloweringTree: return "flowering tree";
        case PieceKind::Cecropia: return "cecropia";
        case PieceKind::TreeFern: return "tree fern";
        case PieceKind::Beech: return "beech";
        case PieceKind::Poplar: return "poplar";
        case PieceKind::Pine: return "pine";
        case PieceKind::Larch: return "larch";
        case PieceKind::Olive: return "olive";
        case PieceKind::Willow: return "willow";
        case PieceKind::Mangrove: return "mangrove";
        case PieceKind::MountainPine: return "mountain pine";
        case PieceKind::Hedge: return "hedge";
        case PieceKind::Cypress: return "cypress";
        case PieceKind::StonePine: return "stone pine";
        case PieceKind::Sequoia: return "sequoia";
        case PieceKind::DragonTree: return "dragon tree";
    }
    return is_own_piece(kind) ? "own" : "unknown";
}

std::span<const PieceKind> pieces_of(Biome biome) {
    using K = PieceKind;
    static constexpr std::array kIce{K::IceBlocks, K::SnowyBoulder};
    static constexpr std::array kTundra{K::DwarfShrub, K::MossyBoulder, K::SnowyBoulder, K::MountainPine};
    static constexpr std::array kColdSteppe{K::DryBush, K::StandingStones, K::Boulder};
    static constexpr std::array kTaiga{K::Spruce, K::SnowySpruce, K::Pine,         K::Larch,
                                       K::Birch,  K::Log,         K::MossyBoulder, K::MountainPine,
                                       K::DwarfShrub};
    static constexpr std::array kColdDesert{K::SandstoneSpire, K::StandingStones, K::DryBush};
    static constexpr std::array kGrassland{K::Oak, K::Poplar, K::Bush, K::Boulder, K::Olive, K::Willow, K::Hedge,
                                           K::Cypress, K::StonePine};
    static constexpr std::array kTemperate{K::Oak,  K::Beech, K::Birch, K::Pine,
                                           K::Poplar, K::Bush, K::Log,   K::MossyBoulder, K::Willow, K::Hedge, K::Sequoia};
    static constexpr std::array kDesert{K::SandstoneArch, K::SandstoneSpire, K::Saguaro, K::BarrelCactus, K::DryBush, K::DragonTree};
    static constexpr std::array kSavanna{K::Acacia, K::Baobab, K::TermiteMound, K::DryBush, K::Mangrove};
    static constexpr std::array kTropical{K::GiantTree, K::JungleTree, K::Banyan,   K::FloweringTree,
                                          K::Cecropia,  K::Palm,       K::TreeFern, K::Bush, K::Mangrove};
    switch (biome) {
        case Biome::Sea: break;
        case Biome::Ice: return kIce;
        case Biome::Tundra: return kTundra;
        case Biome::ColdSteppe: return kColdSteppe;
        case Biome::Taiga: return kTaiga;
        case Biome::ColdDesert: return kColdDesert;
        case Biome::Grassland: return kGrassland;
        case Biome::TemperateForest: return kTemperate;
        case Biome::Desert: return kDesert;
        case Biome::Savanna: return kSavanna;
        case Biome::TropicalForest: return kTropical;
    }
    return {};
}

std::vector<PieceCell> piece_cells(const DeepBall& ball, PieceKind kind, const Vec3& foot, std::uint64_t seed,
                                   int level, std::optional<double> heading) {
    Random random(derive_seed(seed, static_cast<std::uint64_t>(kind)));
    return piece_cells(ball, piece_design(kind, random, heading), foot, seed, level);
}

// ---------------------------------------------------------------------------
// The cells of a piece, in phases: where it stands (Foot), the columns round
// it (Columns), what its parts put in them (PieceCells), and of that what
// hangs together from the ground.

namespace {

/// Where a piece stands, a corner of the grid, and the cells of its level there.
struct Foot {
    const DeepBall* ball;
    DeepCellId under;  ///< the finest cell the place asked for is in
    int level;
    int depth;    ///< of the level's columns
    double cell;  ///< how thick the level's cells are (m)
    Vec3 up, east, north;
    std::uint32_t band_first, band_end;  ///< the shells of its band
    std::uint32_t ground;                ///< the boundary it is on, of the level's cells, from the band's first
    double base;                         ///< the radius there (m)

    /// The shell a boundary of the level's cells is under.
    [[nodiscard]] std::uint32_t shell_at(std::uint32_t i) const {
        return static_cast<std::uint32_t>(std::min<std::uint64_t>(band_first + (std::uint64_t{i} << level), band_end));
    }
    [[nodiscard]] double radius_at(std::uint32_t i) const { return ball->boundary(shell_at(i)); }
};

/// The foot of a piece to stand at `place`: a corner of the triangle it is
/// in, on the boundary of the shells nearest to it. Of the finest cells the
/// corner at the right angle, across the longest edge, where the fewest
/// triangles meet; of coarser ones the nearest, so that the piece moves the
/// least.
Foot foot_at(const DeepBall& ball, const Vec3& place, int level) {
    const std::optional<DeepCellId> under = ball.locate(place);
    const double cell = std::ldexp(ball.shell_thickness(), level);
    if (!under || place.length() < 1e3 * cell) {
        throw std::invalid_argument("piece_cells: the foot must be in the ball, over its centre");
    }
    const int depth = under->depth - 2 * level;
    if (level < 0 || depth < 0) throw std::invalid_argument("piece_cells: no such level");

    const SphericalTri t = path_triangle(under->base, depth, under->path >> (2 * level));
    const std::array<Vec3, 3> c{t.a, t.b, t.c};
    std::size_t at_foot = 0;
    double best = -1e9;
    for (std::size_t k = 0; k < 3; ++k) {
        const double value = level == 0 ? (c[(k + 1) % 3] - c[(k + 2) % 3]).length()
                                        : -(c[k] - place.normalized()).length();
        if (value > best) {
            best = value;
            at_foot = k;
        }
    }
    const Vec3 up = c[at_foot].normalized();
    const Vec3 east = cross(std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}, up).normalized();
    const auto [band_first, band_end] = ball.band(under->depth);
    Foot foot{.ball = &ball,
              .under = *under,
              .level = level,
              .depth = depth,
              .cell = cell,
              .up = up,
              .east = east,
              .north = cross(up, east),
              .band_first = band_first,
              .band_end = band_end,
              .ground = (under->shell - band_first) >> level,
              .base = 0.0};
    if (place.length() - foot.radius_at(foot.ground) > foot.radius_at(foot.ground + 1) - place.length()) ++foot.ground;
    foot.base = foot.radius_at(foot.ground);
    return foot;
}

struct Column {
    std::uint64_t path;
    std::uint8_t base;
    std::array<std::uint32_t, 3> at;  ///< its corners, in Columns::corners
    unsigned axis = 0;                ///< which of them is the foot's, by bit
    double drawn = 0.0;               ///< for the caps

    [[nodiscard]] bool has(std::uint32_t corner) const { return std::ranges::find(at, corner) != at.end(); }
};

/// The columns within reach of a foot, and their corners on the ground.
class Columns {
public:
    Columns(const Foot& foot, double reach, std::uint64_t seed) : cell_(foot.cell) {
        const std::vector<detail::PathTriangle> near_foot =
            detail::triangles_near(foot.up, (reach + 0.1 * cell_) / foot.base, foot.depth);
        all.reserve(near_foot.size());
        // To the millimetre: the same from each of the triangles that share
        // one. By where they are, in a table at least twice as large.
        using Flat = std::pair<std::int64_t, std::int64_t>;
        std::vector<std::pair<Flat, std::uint32_t>> table(std::bit_ceil(6 * near_foot.size() + 1), {{}, ~0u});
        const auto corner_of = [&](const Flat& flat) {
            std::size_t at = derive_seed(static_cast<std::uint64_t>(flat.first), static_cast<std::uint64_t>(flat.second));
            for (;; ++at) {
                auto& [key, index] = table[at & (table.size() - 1)];
                if (index == ~0u) {
                    key = flat;
                    index = static_cast<std::uint32_t>(corners.size());
                    corners.push_back({static_cast<double>(flat.first) * 1e-3, static_cast<double>(flat.second) * 1e-3, 0.0});
                }
                if (key == flat) return index;
            }
        };
        for (const detail::PathTriangle& near : near_foot) {
            Column column{near.path, near.base, {}, 0, 0.0};
            const std::array<Vec3, 3> at{near.tri.a, near.tri.b, near.tri.c};
            for (std::size_t k = 0; k < 3; ++k) {
                const Vec3 d = (at[k] - foot.up) * foot.base;
                const Flat flat{std::llround(dot(d, foot.east) * 1e3), std::llround(dot(d, foot.north) * 1e3)};
                column.at[k] = corner_of(flat);
                if (corners[column.at[k]].length() < 0.05 * cell_) column.axis |= 1u << k;
            }
            column.drawn = Random(derive_seed(seed, near.path)).unit();
            all.push_back(column);
        }
        trunk = static_cast<std::size_t>(std::ranges::find_if(all, [](const Column& c) { return c.axis != 0; }) - all.begin());
    }

    [[nodiscard]] Vec3 middle(const Column& column) const {
        return (corners[column.at[0]] + corners[column.at[1]] + corners[column.at[2]]) * (1.0 / 3.0);
    }

    /// The column a place over the ground is in, or the nearest to it.
    [[nodiscard]] std::size_t column_at(const Vec3& p) const {
        std::size_t nearest = 0;
        double most = -kFar;
        for (std::size_t j = 0; j < all.size(); ++j) {
            const std::array<Vec3, 3> at{corners[all[j].at[0]], corners[all[j].at[1]], corners[all[j].at[2]]};
            if (std::abs(at[0].x - p.x) > 3.0 * cell_ || std::abs(at[0].y - p.y) > 3.0 * cell_) continue;
            const Vec3 centre = middle(all[j]);
            double in = kFar;  // from the nearest side
            for (std::size_t k = 0; k < 3; ++k) {
                const Vec3 side = at[(k + 1) % 3] - at[k];
                const Vec3 n = Vec3{-side.y, side.x, 0.0}.normalized();
                in = std::min(in, dot(p - at[k], n) * (dot(centre - at[k], n) < 0.0 ? -1.0 : 1.0));
            }
            if (in > most) {
                most = in;
                nearest = j;
            }
        }
        return nearest;
    }

    // A stem of the finest cells stands round a corner where the right angles
    // of its triangles meet, as the foot. The next such corner is that across
    // the longest side of one of them: the two stems share that side, and the
    // cells from one to the other are slopes.

    /// The corner nearest to a place that a stem may stand round, if there is
    /// one near.
    [[nodiscard]] std::optional<std::uint32_t> stem_corner(const Vec3& p) const {
        std::optional<std::uint32_t> corner;
        double least = 1.5 * cell_;
        for (std::uint32_t i = 0; i < corners.size(); ++i) {
            const double off = (corners[i] - p).length();
            if (off < least && stands_at(i)) {
                least = off;
                corner = i;
            }
        }
        return corner;
    }

    /// Of a stem's corner and those next to it, the nearest to a place.
    [[nodiscard]] std::uint32_t next_corner(std::uint32_t from, const Vec3& to) const {
        std::uint32_t best_corner = from;
        double least = (corners[from] - to).length();
        if (least < 0.45 * cell_) return from;  // no other is nearer
        for (const Column& own : all) {
            if (!own.has(from)) continue;
            const std::size_t k = right_angle(own);
            if (own.at[k] != from) continue;
            const std::uint32_t a = own.at[(k + 1) % 3], b = own.at[(k + 2) % 3];
            for (const Column& other : all) {
                if (!other.has(a) || !other.has(b)) continue;
                const std::uint32_t apex = other.at[right_angle(other)];
                if (apex == from || apex == a || apex == b) continue;
                const double off = (corners[apex] - to).length();
                if (off < least && stands_at(apex)) {
                    least = off;
                    best_corner = apex;
                }
            }
        }
        return best_corner;
    }

    /// The corners of the columns round one (some of them twice).
    [[nodiscard]] std::vector<std::uint32_t> corners_round(std::uint32_t corner) const {
        std::vector<std::uint32_t> out;
        for (const Column& column : all) {
            if (column.has(corner)) out.insert(out.end(), column.at.begin(), column.at.end());
        }
        return out;
    }

    std::vector<Column> all;
    std::vector<Vec3> corners;
    /// In coarser cells a stem all around the foot would be too thick: it is
    /// this column alone (none of them, if none is at the foot).
    std::size_t trunk = 0;

private:
    /// Which of a column's corners is at its right angle.
    [[nodiscard]] std::size_t right_angle(const Column& column) const {
        std::size_t apex = 0;
        double longest = -1.0;
        for (std::size_t k = 0; k < 3; ++k) {
            const double side = (corners[column.at[(k + 1) % 3]] - corners[column.at[(k + 2) % 3]]).length();
            if (side > longest) {
                longest = side;
                apex = k;
            }
        }
        return apex;
    }
    /// Whether all the angles at a corner are right.
    [[nodiscard]] bool stands_at(std::uint32_t corner) const {
        return std::ranges::all_of(
            all, [&](const Column& column) { return !column.has(corner) || column.at[right_angle(column)] == corner; });
    }

    double cell_;
};

/// What the parts of a piece put in the cells of the columns, part by part.
class PieceCells {
public:
    /// In `layers` layers of cells (> 0), from the boundary `first` on.
    PieceCells(const Foot& foot, const Columns& columns, std::uint32_t first, std::uint32_t layers)
        : foot_(foot),
          columns_(columns),
          first_(first),
          layers_(layers),
          at_ground_(foot.ground - first),
          made_(columns.all.size() * layers),
          heights_(layers + 1),
          within_(columns.corners.size() * (layers + 1)),
          reached_(columns.corners.size()),
          trunk_at_(layers, columns.trunk) {
        for (std::uint32_t l = 0; l <= layers; ++l) heights_[l] = foot.radius_at(first + l) - foot.base;
    }

    void add(const Part& part) {
        if (foot_.level > 0 && part.path) {
            add_column_by_column(part);
            return;
        }
        Span span{0, layers_};
        if (part.solid || part.path) {
            std::ranges::fill(within_, std::uint8_t{0});
            std::ranges::fill(reached_, std::uint8_t{0});
            if (part.path) {
                if (!take_corners_along(part)) return;
            } else {
                span = take_corners_in(part);
            }
        }
        for (std::size_t j = 0; j < columns_.all.size(); ++j) fill_column(part, j, span);
    }

    /// In coarse cells the stem may end a cell short of its crown: it goes on
    /// up to it.
    void close_stem() {
        if (foot_.level == 0 || columns_.trunk == columns_.all.size()) return;
        const auto up_the_stem = [&](std::uint32_t l) -> Made& { return made_[trunk_at_[l] * layers_ + l]; };
        for (std::uint32_t l = 1; l + 1 < layers_; ++l) {
            if (up_the_stem(l).material == DeepMaterial::Air && up_the_stem(l - 1).material != DeepMaterial::Air &&
                up_the_stem(l + 1).material != DeepMaterial::Air) {
                up_the_stem(l) = {up_the_stem(l - 1).material, CellShape::Normal};
            }
        }
    }

    /// The cells that hang from the ground. Where a solid is thin, crumbs of
    /// it are left between the corners: what does not hang from it, cell by
    /// cell by their corners, goes.
    [[nodiscard]] std::vector<PieceCell> hanging_together() const {
        // The corners by boundary, then the ground.
        std::vector<std::uint32_t> to(within_.size() + 1);
        std::iota(to.begin(), to.end(), std::uint32_t{0});
        const auto root = [&](std::uint32_t i) {
            while (to[i] != i) i = to[i] = to[to[i]];
            return i;
        };
        const auto the_ground = static_cast<std::uint32_t>(within_.size());
        const auto corner_at = [&](const Column& column, std::size_t k, std::uint32_t l) {
            return static_cast<std::uint32_t>(column.at[k] * (layers_ + 1) + l);
        };
        for (std::size_t j = 0; j < columns_.all.size(); ++j) {
            const Column& column = columns_.all[j];
            for (std::uint32_t l = 0; l < layers_; ++l) {
                const Made& m = made_[j * layers_ + l];
                if (m.material == DeepMaterial::Air) continue;
                const CellHeights h = cell_heights(m.shape);
                const std::uint32_t one = corner_at(column, 0, l + h.bottom[0]);
                if (l <= at_ground_) to[root(one)] = root(the_ground);
                for (std::size_t k = 0; k < 3; ++k) {
                    to[root(corner_at(column, k, l + h.bottom[k]))] = root(one);
                    to[root(corner_at(column, k, l + h.top[k]))] = root(one);
                }
            }
        }
        std::vector<PieceCell> out;
        for (std::size_t j = 0; j < columns_.all.size(); ++j) {
            const Column& column = columns_.all[j];
            for (std::uint32_t l = 0; l < layers_; ++l) {
                const Made& m = made_[j * layers_ + l];
                if (m.material == DeepMaterial::Air) continue;
                if (root(corner_at(column, 0, l + cell_heights(m.shape).bottom[0])) != root(the_ground)) continue;
                out.push_back({{.path = column.path << (2 * foot_.level),
                                .shell = foot_.shell_at(first_ + l),
                                .base = column.base,
                                .depth = foot_.under.depth},
                               m.material,
                               m.shape});
            }
        }
        return out;
    }

private:
    struct Made {
        DeepMaterial material = DeepMaterial::Air;
        CellShape shape = CellShape::Normal;
        bool operator==(const Made&) const = default;
    };
    /// The layers with any of a part.
    struct Span {
        std::uint32_t from, to;
    };

    /// A stem in coarser cells: one column in each layer, that its path goes
    /// through.
    void add_column_by_column(const Part& part) {
        std::size_t j = 0;
        for (std::uint32_t l = 0; l < layers_; ++l) {
            const double z = std::max(0.0, 0.5 * (heights_[l] + heights_[l + 1]));
            if (l == 0 || z > 0.0) j = columns_.column_at(part.path(z));
            if (!part.fork) trunk_at_[l] = j;
            Made& there = made_[j * layers_ + l];
            if (std::max(0.0, heights_[l + 1]) > part.z1) continue;
            if (there.material != DeepMaterial::Air && there.shape == CellShape::Normal) continue;
            there = {part.material, CellShape::Normal};
        }
    }

    /// Takes the corners within a stem that bends, from the corner nearest to
    /// where it leaves the ground. False if there is none.
    bool take_corners_along(const Part& part) {
        const std::optional<std::uint32_t> start = columns_.stem_corner(part.path(0.0));
        if (!start) return false;
        std::uint32_t corner = *start;
        std::vector<std::uint32_t> around_it = columns_.corners_round(corner);
        for (std::uint32_t l = 0; l <= layers_ && heights_[l] <= part.z1; ++l) {
            if (l > at_ground_) {
                const std::uint32_t next = columns_.next_corner(corner, part.path(heights_[l]));
                if (next != corner) {
                    corner = next;
                    around_it = columns_.corners_round(corner);
                }
            }
            for (const std::uint32_t i : around_it) within_[i * (layers_ + 1) + l] = reached_[i] = 1;
        }
        return true;
    }

    /// Takes the corners within a solid, and gives the layers it is in. Only
    /// within its box: a tree is of many small solids.
    Span take_corners_in(const Part& part) {
        // Coarse cells are nearly as large as a crown: it takes the corners
        // just out of it too, not to fall between them.
        const double out_of = foot_.level == 0 ? 0.0 : foot_.level == 1 ? 0.1 * foot_.cell : 0.3 * foot_.cell;
        std::uint32_t lowest = at_ground_, highest = layers_ + 1;
        while (lowest < highest && !part.solid.may_hold_at(heights_[lowest], out_of)) ++lowest;
        while (highest > lowest && !part.solid.may_hold_at(heights_[highest - 1], out_of)) --highest;
        Span span{layers_, 0};
        for (std::size_t i = 0; i < columns_.corners.size(); ++i) {
            const Vec3& corner = columns_.corners[i];
            if (!part.solid.may_hold_over(corner.x, corner.y, out_of)) continue;
            std::uint8_t* in = &within_[i * (layers_ + 1)];
            for (std::uint32_t l = lowest; l < highest; ++l) {
                if (!part.solid.holds({corner.x, corner.y, heights_[l]}, out_of)) continue;
                in[l] = reached_[i] = 1;
                span.from = std::min(span.from, l);
                span.to = std::max(span.to, l + 1);
            }
            if (part.rooted && in[at_ground_] != 0) {
                std::fill(in, in + at_ground_, std::uint8_t{1});
                span.from = 0;
            }
        }
        if (span.from > 0) --span.from;
        span.to = std::min(span.to + 1, layers_);
        return span;
    }

    /// The corners of a column within an upright stem at a boundary, by bit.
    [[nodiscard]] unsigned stem_corners(const Part& part, std::size_t j, std::uint32_t l) const {
        double z = heights_[l];
        if (z < 0.0) {
            if (!part.rooted) return 0u;
            z = 0.0;
        }
        if (z >= part.z0 && z <= part.z1) return foot_.level == 0 || part.pointed || j == columns_.trunk ? 7u : 0u;
        return part.pointed && z > part.z1 && z <= part.z1 + foot_.cell ? columns_.all[j].axis : 0u;
    }

    /// Whether a column's run of cells of a part, up to `layer`, has a cap.
    [[nodiscard]] bool capped(const Part& part, const Column& column, std::uint32_t layer) const {
        if (!part.cap) return false;
        if (!part.cap_where) return column.drawn < part.cap_share;
        // At the column's middle, a little apart from its neighbours'.
        const Vec3 middle = columns_.middle(column);
        return part.cap_where({middle.x, middle.y, heights_[layer]}) + 0.25 * (column.drawn - 0.5) > 0.0;
    }

    /// Puts a part in a column's cells, by the corners of theirs within it.
    void fill_column(const Part& part, std::size_t j, Span span) {
        const Column& column = columns_.all[j];
        const bool by_corners = part.solid || part.path;
        if (by_corners ? (reached_[column.at[0]] | reached_[column.at[1]] | reached_[column.at[2]]) == 0
                       : column.axis == 0) {
            return;
        }
        const auto corners_in = [&](std::uint32_t l) {
            if (!by_corners) return stem_corners(part, j, l);
            unsigned in = 0;
            for (std::size_t k = 0; k < 3; ++k) in |= unsigned{within_[column.at[k] * (layers_ + 1) + l]} << k;
            return in;
        };
        unsigned bottom = corners_in(span.from);
        Made* last = nullptr;
        std::uint32_t last_layer = 0;
        const auto close = [&] {  // the air over a run of cells
            if (last != nullptr && capped(part, column, last_layer)) last->material = *part.cap;
            last = nullptr;
        };
        for (std::uint32_t l = span.from; l < span.to; ++l) {
            const unsigned top = corners_in(l + 1);
            std::optional<CellShape> shape = shape_between(bottom, top);
            // In coarse cells a flat crown may hold one boundary alone,
            // and no cell between two: it is the cell under it.
            if (foot_.level > 0 && part.solid && bottom == 0 && top == 7 && l + 2 <= layers_ && corners_in(l + 2) == 0) {
                shape = CellShape::Normal;
            }
            bottom = top;
            if (!shape) {
                close();
                continue;
            }
            const Made here{part.material, *shape};
            Made& there = made_[j * layers_ + l];
            // Of two parts in a cell, the one that fills more of it.
            if (there.material == DeepMaterial::Air || volume_share(*shape) > volume_share(there.shape)) there = here;
            last = there == here ? &there : nullptr;
            last_layer = l;
        }
        close();
    }

    const Foot& foot_;
    const Columns& columns_;
    std::uint32_t first_, layers_;
    std::uint32_t at_ground_;            ///< the foot's boundary, from first_
    std::vector<Made> made_;             ///< by column, then layer
    std::vector<double> heights_;        ///< of the boundaries, over the foot
    std::vector<std::uint8_t> within_;   ///< of a part, whether each corner is within it at each boundary
    std::vector<std::uint8_t> reached_;  ///< at any
    std::vector<std::size_t> trunk_at_;  ///< the stem's column in each layer of coarser cells
};

/// The parts of a piece in the cells of a level: in coarser ones its trunk
/// and boughs are one stem.
std::vector<Part> parts_at(const modelling::Piece& piece, int level) {
    std::vector<Part> parts = piece.parts;
    if (level == 0) return parts;
    std::erase_if(parts, [](const Part& part) { return part.inner; });
    const bool stem = piece.trunk > 0.0;
    const DeepMaterial wood = piece.parts.front().material;
    if (stem) parts.push_back(bent_stem(wood, piece.trunk, piece.path));
    if (level > 1) {
        std::erase_if(parts, [&](const Part& part) {
            return part.fork || (stem && part.solid && part.material == wood);
        });
    }
    return parts;
}

}  // namespace

std::vector<PieceCell> piece_cells(const DeepBall& ball, const modelling::Piece& piece, const Vec3& foot,
                                   std::uint64_t seed, int level) {
    if (!(piece.reach > 0.0 && piece.height > 0.0) || !std::isfinite(piece.reach) || !std::isfinite(piece.height)) {
        throw std::invalid_argument("piece_cells: the reach and the height of a piece must be > 0");
    }
    if (piece.parts.empty()) return {};
    const Foot stands = foot_at(ball, foot, level);

    const auto below = std::max<std::uint32_t>(2, static_cast<std::uint32_t>(std::ceil(kRootsM / stands.cell)));
    const auto above = static_cast<std::uint32_t>(std::ceil(piece.height / stands.cell)) + 1;
    const std::uint32_t first = stands.ground > below ? stands.ground - below : 0;
    const std::uint32_t end = std::min(stands.ground + above, (stands.band_end - stands.band_first) >> level);
    if (end <= first) return {};

    const Columns columns(stands, piece.reach, seed);
    PieceCells cells(stands, columns, first, end - first);
    for (const Part& part : parts_at(piece, level)) cells.add(part);
    cells.close_stem();
    return cells.hanging_together();
}

}  // namespace sphorex::procgen
