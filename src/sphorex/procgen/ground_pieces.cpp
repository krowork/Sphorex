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

namespace {

constexpr double kTurn = 2.0 * std::numbers::pi;

/// Of a place: x and y on the ground, z over the foot (m).
using Field = std::function<double(const Vec3&)>;

constexpr double kFar = 1e9;

/// Where a trunk is at each height, over the ground from its foot (z: 0).
/// It leans under 0.6 m per metre, or its coarse cells would part.
using Path = std::function<Vec3(double)>;

/// A solid, or several together: a field that is how far a place is within
/// it (m, about; out of it, < 0), and a box around it, out of which the field
/// is not asked for.
struct Solid {
    Field field;
    std::vector<Solid> all;  ///< instead of a field
    Vec3 low{-kFar, -kFar, -kFar};
    Vec3 high{kFar, kFar, kFar};

    Solid() = default;
    /// Round the foot's vertical, no farther out than `wide` nor higher
    /// than `tall`.
    explicit Solid(Field f, double wide = kFar, double tall = kFar)
        : field(std::move(f)), low{-wide, -wide, -kFar}, high{wide, wide, tall} {}
    Solid(Field f, const Vec3& low_corner, const Vec3& high_corner)
        : field(std::move(f)), low(low_corner), high(high_corner) {}

    explicit operator bool() const { return static_cast<bool>(field) || !all.empty(); }

    /// Is a place in it, or within about `out` of it? (The flattest ellipsoid
    /// is some kFlat times as wide as high: its field changes as much slower
    /// along its width.)
    [[nodiscard]] bool holds(const Vec3& p, double out) const {
        const double m = kFlat * out;
        if (p.x < low.x - m || p.x > high.x + m || p.y < low.y - m || p.y > high.y + m || p.z < low.z - m ||
            p.z > high.z + m) {
            return false;
        }
        if (all.empty()) return field(p) >= -out;
        return std::ranges::any_of(all, [&](const Solid& s) { return s.holds(p, out); });
    }
    /// Whether holds() may be true at any height over a place on the ground,
    /// and at a height over any place.
    [[nodiscard]] bool may_hold_over(double x, double y, double out) const {
        const double m = kFlat * out;
        return !(x < low.x - m || x > high.x + m || y < low.y - m || y > high.y + m);
    }
    [[nodiscard]] bool may_hold_at(double z, double out) const {
        const double m = kFlat * out;
        return !(z < low.z - m || z > high.z + m);
    }

private:
    static constexpr double kFlat = 3.2;
};

struct Part {
    DeepMaterial material = DeepMaterial::Rock;
    Solid solid;  ///< none for a stem
    /// A stem: the columns round the foot's corner, from z0 to z1.
    double z0 = 0.0, z1 = 0.0;
    /// A stem that ends in a point, a cell higher.
    bool pointed = false;
    /// A stem that bends: its columns go from a corner to the next after it,
    /// in slopes. None: straight up.
    Path path;
    /// A stem that is a fork of another: not in the coarsest cells.
    bool fork = false;
    /// Goes on down under the foot as it is there.
    bool rooted = false;
    /// What its cells under the air hold instead, if anything, in this share
    /// of its columns.
    std::optional<DeepMaterial> cap;
    double cap_share = 1.0;
    /// Or, if given, where this is over 0.
    Field cap_where;
};

struct Piece {
    std::vector<Part> parts;
    double reach = 1.0;   ///< all of it is within this of the foot, on the ground (m)
    double height = 1.0;  ///< and under this (m)
    /// A stem of the first part's material this high (m) in coarser cells,
    /// which could miss its trunk; 0: none.
    double trunk = 0.0;
    Path path = {};  ///< of that stem; none: straight up
};

Solid ellipsoid(const Vec3& c, const Vec3& r) {
    const double least = std::min({r.x, r.y, r.z});
    return {[=](const Vec3& p) {
                const Vec3 q{(p.x - c.x) / r.x, (p.y - c.y) / r.y, (p.z - c.z) / r.z};
                return (1.0 - q.length()) * least;
            },
            c - r, c + r};
}

/// A rod between two points, of a radius at each.
Solid rod(const Vec3& a, const Vec3& b, double ra, double rb) {
    const Vec3 way = b - a;
    const double length2 = dot(way, way);
    const double most = std::max(ra, rb);
    const Vec3 round{most, most, most};
    return {[=](const Vec3& p) {
                const double t = std::clamp(dot(p - a, way) / length2, 0.0, 1.0);
                return ra + (rb - ra) * t - (p - a - way * t).length();
            },
            Vec3{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)} - round,
            Vec3{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)} + round};
}

/// A solid round the foot's vertical, of a radius by its height, `wide` at
/// most.
template <class Radius>
Solid turned(double wide, Radius radius) {
    return Solid([radius](const Vec3& p) { return radius(p.z) - std::sqrt(p.x * p.x + p.y * p.y); }, wide);
}

/// The same round a path, which goes no farther than `lean` from the foot.
template <class Radius>
Solid turned_along(const Path& path, double lean, double wide, Radius radius) {
    return Solid([=](const Vec3& p) {
        const Vec3 middle = path(p.z);
        return radius(p.z) - std::hypot(p.x - middle.x, p.y - middle.y);
    }, wide + lean);
}

Solid all_of(std::vector<Solid> solids) {
    Solid out;
    out.low = Vec3{kFar, kFar, kFar};
    out.high = Vec3{-kFar, -kFar, -kFar};
    for (const Solid& s : solids) {
        out.low = {std::min(out.low.x, s.low.x), std::min(out.low.y, s.low.y), std::min(out.low.z, s.low.z)};
        out.high = {std::max(out.high.x, s.high.x), std::max(out.high.y, s.high.y), std::max(out.high.z, s.high.z)};
    }
    out.all = std::move(solids);
    return out;
}

/// A block cut by planes, each at a distance from its middle.
Solid cut_block(const Vec3& c, std::vector<std::pair<Vec3, double>> planes) {
    return Solid([=, planes = std::move(planes)](const Vec3& p) {
        double least = 1e9;
        for (const auto& [n, d] : planes) least = std::min(least, d - dot(p - c, n));
        return least;
    });
}

Vec3 around(double angle, double radius, double z) {
    return {radius * std::cos(angle), radius * std::sin(angle), z};
}

/// A trunk `h` high that leans `lean` out at its top, most of it near the
/// foot if `early` is over 1, and sways `sway` to a side on its way, through
/// `bows` bows.
Path bent(double h, double angle, double lean, double early = 1.0, double sway = 0.0, double bows = 1.0) {
    const Vec3 out = around(angle, 1.0, 0.0), side = around(angle + kTurn / 4.0, 1.0, 0.0);
    return [=](double z) {
        const double t = std::clamp(z / h, 0.0, 1.0);
        return out * (lean * (1.0 - std::pow(1.0 - t, early))) + side * (sway * std::sin(0.5 * kTurn * bows * t));
    };
}

/// A crown: an ellipsoid with a dome over it and lumps around.
Solid crown(Random& random, const Vec3& c, const Vec3& r, int lumps, double lump) {
    std::vector<Solid> solids{ellipsoid(c, r), ellipsoid(c + Vec3{0.0, 0.0, 0.6 * r.z}, {0.6 * r.x, 0.6 * r.y, 0.8 * r.z})};
    const double start = random.uniform(0.0, kTurn);
    for (int i = 0; i < lumps; ++i) {
        const double a = start + kTurn * (i + random.uniform(-0.25, 0.25)) / lumps;
        const double up = random.uniform(-0.35, 0.6);
        const double out = std::sqrt(1.0 - up * up) * 0.75;
        const double size = lump * random.uniform(0.8, 1.2);
        solids.push_back(ellipsoid(c + Vec3{r.x * out * std::cos(a), r.y * out * std::sin(a), r.z * up},
                                   {size, size, 0.8 * size}));
    }
    return all_of(std::move(solids));
}

/// A stone: a block cut by planes all around, its foot in the ground.
Solid stone(Random& random, const Vec3& c, const Vec3& r) {
    std::vector<std::pair<Vec3, double>> planes;
    const auto add = [&](const Vec3& n) {
        const Vec3 u = n.normalized();
        planes.emplace_back(u, Vec3{u.x * r.x, u.y * r.y, u.z * r.z}.length() * random.uniform(0.78, 1.0));
    };
    const double start = random.uniform(0.0, kTurn);
    for (int i = 0; i < 6; ++i) add(around(start + kTurn * (i + random.uniform(-0.2, 0.2)) / 6.0, 1.0, 0.1));
    for (int i = 0; i < 4; ++i) add(around(start + kTurn * (i + random.uniform(0.0, 1.0)) / 4.0, 1.0, 1.1));
    add({random.uniform(-0.2, 0.2), random.uniform(-0.2, 0.2), 1.0});
    return cut_block(c, std::move(planes));
}

/// Cones over each other from z0 to z1, the lowest `wide`.
Solid conifer(double z0, double z1, double wide, int tiers) {
    return turned(wide, [=](double z) {
        if (z < z0 || z > z1) return -1.0;
        const double tier = (z1 - z0) / tiers;
        const double k = std::min(std::floor((z - z0) / tier), tiers - 1.0);
        const double within = (z - z0 - k * tier) / tier;
        // Narrower tiers would fall between the corners of the grid.
        const double foot = 2.0 + (wide - 2.0) * (1.0 - k / (tiers - 1.0));
        const double top = std::max(0.9, 0.45 * foot);
        return foot + (top - foot) * within;
    });
}

/// Fronds, `wide` long, that rise from a heart on a stem that ends at `top`
/// and droop to their tips.
Solid fronds(const Vec3& top, double wide, int count, double turn) {
    const double droop = 0.7 / wide;
    return Solid([=](const Vec3& p) {
        const double x = p.x - top.x, y = p.y - top.y;
        const double out = std::hypot(x, y);
        const double a = std::remainder(std::atan2(y, x) - turn, kTurn / count);
        const double middle = top.z + 0.9 + 0.35 * out - droop * out * out;
        const double across = out < 1.4 ? 2.0 : 0.95 - out * std::abs(std::sin(a));
        return std::min({across, wide - out, (out < 1.4 ? 2.4 : 1.0) - std::abs(p.z - middle)});
    }, top - Vec3{wide, wide, 2.5}, top + Vec3{wide, wide, 4.0});
}

/// Where snow lies on a tree `height` high: in drifts some
/// metres wide, more on the side the wind brought it to and towards the top,
/// and more on some trees than on others.
Field drifts(Random& random, double height) {
    struct Wave {
        Vec3 way;
        double phase = 0.0;
    };
    std::array<Wave, 5> waves;
    for (Wave& w : waves) {
        const double length = random.uniform(2.5, 6.0);
        w.way = around(random.uniform(0.0, kTurn), 1.0, random.uniform(-1.0, 1.0)).normalized() * (kTurn / length);
        w.phase = random.uniform(0.0, kTurn);
    }
    const Vec3 wind = around(random.uniform(0.0, kTurn), 1.0, 0.0);
    const double load = random.uniform(0.4, 0.9);
    return [=](const Vec3& p) {
        double noise = 0.0;
        for (const Wave& w : waves) noise += std::sin(dot(p, w.way) + w.phase);
        const double side = dot(p, wind) / std::max(1.0, std::hypot(p.x, p.y));
        return load - 0.5 + 0.32 * noise + 0.45 * side + 0.5 * (p.z / height - 0.5);
    };
}

Part stem(DeepMaterial material, double z0, double z1, bool pointed = false) {
    Part out;
    out.material = material;
    out.z0 = z0;
    out.z1 = z1;
    out.pointed = pointed;
    out.rooted = z0 == 0.0;
    return out;
}
Part bent_stem(DeepMaterial material, double z1, Path path, bool fork = false) {
    Part out = stem(material, 0.0, z1);
    out.path = std::move(path);
    out.fork = fork;
    return out;
}
Part part(DeepMaterial material, Solid solid, bool rooted = false, std::optional<DeepMaterial> cap = {},
          double cap_share = 1.0) {
    Part out;
    out.material = material;
    out.solid = std::move(solid);
    out.rooted = rooted;
    out.cap = cap;
    out.cap_share = cap_share;
    return out;
}

Piece design(PieceKind kind, Random& random, std::optional<double> heading) {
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
                     part(M::BeechLeaves, crown(random, {0.0, 0.0, h + 1.5}, {4.0, 4.0, 5.2}, 6, 2.3))},
                    8.0,
                    h + 12.0,
                    h};
        }
        case PieceKind::Poplar: {
            const double h = 17.0 * tall;
            // In coarse cells only its stem is left, of leaves over its foot:
            // the two overlap by a cell, not to part between boundaries.
            return {{stem(M::Bark, 0.0, 0.2 * h), stem(M::PoplarLeaves, 0.2 * h - 1.2, h - 1.0, true),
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
            return {{stem(M::Bark, 0.0, 0.5 * h), part(M::LarchNeedles, conifer(3.0, h - 2.0, 3.3 * size, 4)),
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
            return {{stem(M::Bark, 0.0, 0.5 * h), std::move(needles), std::move(tip)},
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
    throw std::invalid_argument("piece_cells: unknown kind");
}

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
    }
    return "unknown";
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
    static constexpr std::array kGrassland{K::Oak, K::Poplar, K::Bush, K::Boulder, K::Olive, K::Willow, K::Hedge};
    static constexpr std::array kTemperate{K::Oak,  K::Beech, K::Birch, K::Pine,
                                           K::Poplar, K::Bush, K::Log,   K::MossyBoulder, K::Willow, K::Hedge};
    static constexpr std::array kDesert{K::SandstoneArch, K::SandstoneSpire, K::Saguaro, K::BarrelCactus, K::DryBush};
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
    const std::optional<DeepCellId> under = ball.locate(foot);
    const double cell = std::ldexp(ball.shell_thickness(), level);
    if (!under || foot.length() < 1e3 * cell) {
        throw std::invalid_argument("piece_cells: the foot must be in the ball, over its centre");
    }
    const int depth = under->depth - 2 * level;  // of the level's columns
    if (level < 0 || depth < 0) throw std::invalid_argument("piece_cells: no such level");
    Random random(derive_seed(seed, static_cast<std::uint64_t>(kind)));
    const Piece piece = design(kind, random, heading);

    // The foot: a corner of the triangle it is in, on the boundary of the
    // shells nearest to it. Of the finest cells the corner at the right
    // angle, across the longest edge, where the fewest triangles meet; of
    // coarser ones the nearest, so that the piece moves the least.
    const SphericalTri t = path_triangle(under->base, depth, under->path >> (2 * level));
    const std::array<Vec3, 3> c{t.a, t.b, t.c};
    std::size_t at_foot = 0;
    double best = -1e9;
    for (std::size_t k = 0; k < 3; ++k) {
        const double value = level == 0 ? (c[(k + 1) % 3] - c[(k + 2) % 3]).length()
                                        : -(c[k] - foot.normalized()).length();
        if (value > best) {
            best = value;
            at_foot = k;
        }
    }
    const Vec3 up = c[at_foot].normalized();
    const auto [band_first, band_end] = ball.band(under->depth);
    // The shell a boundary of the level's cells is under, from the band's first.
    const auto shell_at = [&, first = band_first, end = band_end](std::uint32_t i) {
        return static_cast<std::uint32_t>(std::min<std::uint64_t>(first + (std::uint64_t{i} << level), end));
    };
    const std::uint32_t cells_in_band = (band_end - band_first) >> level;
    std::uint32_t ground = (under->shell - band_first) >> level;
    if (foot.length() - ball.boundary(shell_at(ground)) > ball.boundary(shell_at(ground + 1)) - foot.length()) ++ground;
    const double base = ball.boundary(shell_at(ground));
    const Vec3 east = cross(std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}, up).normalized();
    const Vec3 north = cross(up, east);

    // The columns within its reach, and their corners on the ground, to the
    // millimetre: the same from each of the triangles that share one.
    using Flat = std::pair<std::int64_t, std::int64_t>;
    std::vector<Vec3> corners;
    struct Column {
        std::uint64_t path;
        std::uint8_t base;
        std::array<std::uint32_t, 3> at;
        unsigned axis = 0;  // which of its corners is the foot's, by bit
        double drawn = 0.0;  // for the caps
    };
    std::vector<Column> columns;
    const std::vector<detail::PathTriangle> near_foot =
        detail::triangles_near(up, (piece.reach + 0.1 * cell) / base, depth);
    columns.reserve(near_foot.size());
    // The corners by where they are, in a table at least twice as large.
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
            const Vec3 d = (at[k] - up) * base;
            const Flat flat{std::llround(dot(d, east) * 1e3), std::llround(dot(d, north) * 1e3)};
            column.at[k] = corner_of(flat);
            if (corners[column.at[k]].length() < 0.05 * cell) column.axis |= 1u << k;
        }
        column.drawn = Random(derive_seed(seed, near.path)).unit();
        columns.push_back(column);
    }
    // In coarser cells a stem all around the corner would be too thick: it
    // is one column.
    std::size_t trunk = columns.size();
    for (std::size_t j = columns.size(); j-- > 0;) {
        if (columns[j].axis != 0) trunk = j;
    }

    // The column a place over the ground is in, or the nearest to it.
    const auto column_at = [&](const Vec3& p) {
        std::size_t nearest = 0;
        double most = -kFar;
        for (std::size_t j = 0; j < columns.size(); ++j) {
            const std::array<Vec3, 3> at{corners[columns[j].at[0]], corners[columns[j].at[1]], corners[columns[j].at[2]]};
            if (std::abs(at[0].x - p.x) > 3.0 * cell || std::abs(at[0].y - p.y) > 3.0 * cell) continue;
            const Vec3 middle = (at[0] + at[1] + at[2]) * (1.0 / 3.0);
            double in = kFar;  // from the nearest side
            for (std::size_t k = 0; k < 3; ++k) {
                const Vec3 side = at[(k + 1) % 3] - at[k];
                const Vec3 n = Vec3{-side.y, side.x, 0.0}.normalized();
                in = std::min(in, dot(p - at[k], n) * (dot(middle - at[k], n) < 0.0 ? -1.0 : 1.0));
            }
            if (in > most) {
                most = in;
                nearest = j;
            }
        }
        return nearest;
    };
    // A stem of the finest cells stands round a corner where the right angles
    // of its triangles meet, as the foot. The next such corner is that across
    // the longest side of one of them: the two stems share that side, and the
    // cells from one to the other are slopes.
    const auto right_angle = [&](const Column& column) {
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
    };
    const auto stands_at = [&](std::uint32_t corner) {  // all its angles are right
        return std::ranges::all_of(columns, [&](const Column& column) {
            return std::ranges::find(column.at, corner) == column.at.end() || column.at[right_angle(column)] == corner;
        });
    };
    const auto next_corner = [&](std::uint32_t from, const Vec3& to) {
        std::uint32_t best_corner = from;
        double least = (corners[from] - to).length();
        if (least < 0.45 * cell) return from;  // no other is nearer
        for (const Column& own : columns) {
            if (std::ranges::find(own.at, from) == own.at.end()) continue;
            const std::size_t k = right_angle(own);
            if (own.at[k] != from) continue;
            const std::uint32_t a = own.at[(k + 1) % 3], b = own.at[(k + 2) % 3];
            for (const Column& other : columns) {
                if (std::ranges::find(other.at, a) == other.at.end() || std::ranges::find(other.at, b) == other.at.end()) {
                    continue;
                }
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
    };

    const auto below = std::max<std::uint32_t>(2, static_cast<std::uint32_t>(std::ceil(kRootsM / cell)));
    const auto above = static_cast<std::uint32_t>(std::ceil(piece.height / cell)) + 1;
    const std::uint32_t first = ground > below ? ground - below : 0;
    const std::uint32_t end = std::min(ground + above, cells_in_band);
    if (end <= first) return {};
    const std::uint32_t layers = end - first;

    struct Made {
        DeepMaterial material = DeepMaterial::Air;
        CellShape shape = CellShape::Normal;
        bool operator==(const Made&) const = default;
    };
    std::vector<Made> made(columns.size() * layers);
    std::vector<double> heights(layers + 1);  // of the boundaries, over the foot
    for (std::uint32_t l = 0; l <= layers; ++l) heights[l] = ball.boundary(shell_at(first + l)) - base;
    // Of a part, whether each corner is within it at each boundary.
    std::vector<std::uint8_t> within(corners.size() * (layers + 1));
    std::vector<std::uint8_t> reached(corners.size());  // at any
    std::vector<Part> parts = piece.parts;
    if (level > 0 && piece.trunk > 0.0) {
        parts.push_back(bent_stem(piece.parts.front().material, piece.trunk, piece.path));
    }
    std::vector<std::size_t> trunk_at(layers, trunk);  // the stem's column in each layer of coarser cells
    // Coarse cells are nearly as large as a crown: it takes the corners just
    // out of it too, not to fall between them.
    const double out_of = level == 0 ? 0.0 : level == 1 ? 0.1 * cell : 0.3 * cell;
    for (const Part& part : parts) {
        // Its trunk and boughs are the stem by then.
        if (level > 1 && piece.trunk > 0.0 && part.solid && part.material == piece.parts.front().material) continue;
        if (level > 1 && part.fork) continue;
        if (level > 0 && part.path) {
            // One column in each layer, that its path goes through.
            std::size_t j = 0;
            for (std::uint32_t l = 0; l < layers; ++l) {
                const double z = std::max(0.0, 0.5 * (heights[l] + heights[l + 1]));
                if (l == 0 || z > 0.0) j = column_at(part.path(z));
                if (!part.fork) trunk_at[l] = j;
                Made& there = made[j * layers + l];
                if (std::max(0.0, heights[l + 1]) > part.z1) continue;
                if (there.material != DeepMaterial::Air && there.shape == CellShape::Normal) continue;
                there = {part.material, CellShape::Normal};
            }
            continue;
        }
        // The layers with any of it.
        std::uint32_t from = layers, to = 0;
        const std::uint32_t at_ground = ground - first;
        const bool by_corners = part.solid || part.path;
        if (by_corners) {
            std::ranges::fill(within, std::uint8_t{0});
            std::ranges::fill(reached, std::uint8_t{0});
        }
        if (part.path) {
            // From the corner nearest to where it leaves the ground.
            const Vec3 start = part.path(0.0);
            std::uint32_t corner = 0;
            double least = kFar;
            for (std::uint32_t i = 0; i < corners.size(); ++i) {
                const double off = (corners[i] - start).length();
                if (off < least && off < 1.5 * cell && stands_at(i)) {
                    least = off;
                    corner = i;
                }
            }
            if (least == kFar) continue;
            std::vector<std::uint32_t> around_it;  // the corners of the columns there
            const auto look_around = [&] {
                around_it.clear();
                for (const Column& column : columns) {
                    if (std::ranges::find(column.at, corner) == column.at.end()) continue;
                    around_it.insert(around_it.end(), column.at.begin(), column.at.end());
                }
            };
            look_around();
            for (std::uint32_t l = 0; l <= layers && heights[l] <= part.z1; ++l) {
                if (l > at_ground) {
                    const std::uint32_t next = next_corner(corner, part.path(heights[l]));
                    if (next != corner) {
                        corner = next;
                        look_around();
                    }
                }
                for (const std::uint32_t i : around_it) within[i * (layers + 1) + l] = reached[i] = 1;
            }
            from = 0;
            to = layers;
        } else if (part.solid) {
            // Only within its box: a tree is of many small solids.
            std::uint32_t lowest = at_ground, highest = layers + 1;
            while (lowest < highest && !part.solid.may_hold_at(heights[lowest], out_of)) ++lowest;
            while (highest > lowest && !part.solid.may_hold_at(heights[highest - 1], out_of)) --highest;
            for (std::size_t i = 0; i < corners.size(); ++i) {
                if (!part.solid.may_hold_over(corners[i].x, corners[i].y, out_of)) continue;
                std::uint8_t* in = &within[i * (layers + 1)];
                for (std::uint32_t l = lowest; l < highest; ++l) {
                    if (!part.solid.holds({corners[i].x, corners[i].y, heights[l]}, out_of)) continue;
                    in[l] = reached[i] = 1;
                    from = std::min(from, l);
                    to = std::max(to, l + 1);
                }
                if (part.rooted && in[at_ground] != 0) {
                    std::fill(in, in + at_ground, std::uint8_t{1});
                    from = 0;
                }
            }
            if (from > 0) --from;
            to = std::min(to + 1, layers);
        } else {
            from = 0;
            to = layers;
        }
        for (std::size_t j = 0; j < columns.size(); ++j) {
            const Column& column = columns[j];
            if (by_corners ? (reached[column.at[0]] | reached[column.at[1]] | reached[column.at[2]]) == 0
                           : column.axis == 0) {
                continue;
            }
            // The corners within it at a boundary.
            const auto corners_in = [&](std::uint32_t l) {
                if (by_corners) {
                    unsigned in = 0;
                    for (std::size_t k = 0; k < 3; ++k) in |= unsigned{within[column.at[k] * (layers + 1) + l]} << k;
                    return in;
                }
                double z = heights[l];
                if (z < 0.0) {
                    if (!part.rooted) return 0u;
                    z = 0.0;
                }
                if (z >= part.z0 && z <= part.z1) return level == 0 || part.pointed || j == trunk ? 7u : 0u;
                return part.pointed && z > part.z1 && z <= part.z1 + cell ? column.axis : 0u;
            };
            unsigned bottom = corners_in(from);
            Made* last = nullptr;
            std::uint32_t last_layer = 0;
            const auto close = [&] {  // the air over a run of cells
                if (last != nullptr && part.cap) {
                    // At the column's middle, a little apart from its neighbours'.
                    const Vec3 middle = (corners[column.at[0]] + corners[column.at[1]] + corners[column.at[2]]) * (1.0 / 3.0);
                    const bool capped = part.cap_where
                                            ? part.cap_where({middle.x, middle.y, heights[last_layer]}) +
                                                      0.25 * (column.drawn - 0.5) > 0.0
                                            : column.drawn < part.cap_share;
                    if (capped) last->material = *part.cap;
                }
                last = nullptr;
            };
            for (std::uint32_t l = from; l < to; ++l) {
                const unsigned top = corners_in(l + 1);
                std::optional<CellShape> shape = shape_between(bottom, top);
                // In coarse cells a flat crown may hold one boundary alone,
                // and no cell between two: it is the cell under it.
                if (level > 0 && part.solid && bottom == 0 && top == 7 && l + 2 <= layers && corners_in(l + 2) == 0) {
                    shape = CellShape::Normal;
                }
                bottom = top;
                if (!shape) {
                    close();
                    continue;
                }
                const Made here{part.material, *shape};
                Made& there = made[j * layers + l];
                // Of two parts in a cell, the one that fills more of it.
                if (there.material == DeepMaterial::Air || volume_share(*shape) > volume_share(there.shape)) there = here;
                last = there == here ? &there : nullptr;
                last_layer = l;
            }
            close();
        }
    }

    // In coarse cells the stem may end a cell short of its crown: it goes on
    // up to it.
    if (level > 0 && trunk < columns.size()) {
        const auto up_the_stem = [&](std::uint32_t l) -> Made& { return made[trunk_at[l] * layers + l]; };
        for (std::uint32_t l = 1; l + 1 < layers; ++l) {
            if (up_the_stem(l).material == DeepMaterial::Air && up_the_stem(l - 1).material != DeepMaterial::Air &&
                up_the_stem(l + 1).material != DeepMaterial::Air) {
                up_the_stem(l) = {up_the_stem(l - 1).material, CellShape::Normal};
            }
        }
    }

    // Where a solid is thin, crumbs of it are left between the corners: what
    // does not hang from the ground, cell by cell by their corners, goes. The
    // corners by boundary, then the ground.
    std::vector<std::uint32_t> to(within.size() + 1);
    std::iota(to.begin(), to.end(), std::uint32_t{0});
    const auto root = [&](std::uint32_t i) {
        while (to[i] != i) i = to[i] = to[to[i]];
        return i;
    };
    const auto the_ground = static_cast<std::uint32_t>(within.size());
    const auto corner_at = [&](const Column& column, std::size_t k, std::uint32_t l) {
        return static_cast<std::uint32_t>(column.at[k] * (layers + 1) + l);
    };
    for (std::size_t j = 0; j < columns.size(); ++j) {
        for (std::uint32_t l = 0; l < layers; ++l) {
            const Made& m = made[j * layers + l];
            if (m.material == DeepMaterial::Air) continue;
            const CellHeights h = cell_heights(m.shape);
            const std::uint32_t one = corner_at(columns[j], 0, l + h.bottom[0]);
            if (first + l <= ground) to[root(one)] = root(the_ground);
            for (std::size_t k = 0; k < 3; ++k) {
                to[root(corner_at(columns[j], k, l + h.bottom[k]))] = root(one);
                to[root(corner_at(columns[j], k, l + h.top[k]))] = root(one);
            }
        }
    }
    std::vector<PieceCell> out;
    for (std::size_t j = 0; j < columns.size(); ++j) {
        for (std::uint32_t l = 0; l < layers; ++l) {
            const Made& m = made[j * layers + l];
            if (m.material == DeepMaterial::Air) continue;
            if (root(corner_at(columns[j], 0, l + cell_heights(m.shape).bottom[0])) != root(the_ground)) continue;
            out.push_back({{.path = columns[j].path << (2 * level),
                            .shell = shell_at(first + l),
                            .base = columns[j].base,
                            .depth = under->depth},
                           m.material,
                           m.shape});
        }
    }
    return out;
}

}  // namespace sphorex::procgen
