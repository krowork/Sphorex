// The trees without their leaves and at each age (bare_design(), aged_design()),
// from the table of the kinds (piece_kinds.hpp).
#include "sphorex/procgen/ground_pieces.hpp"

#include "piece_kinds.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

namespace sphorex::procgen {

using terrain::DeepMaterial;
using namespace modelling;

namespace {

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

/// A palm not grown yet: fewer and shorter fronds on a stem `h` high.
modelling::Piece palm_of(const Ages& of, Random& random, double h, int count, const FrondShape& shape) {
    const double lean = h * random.uniform(0.04, 0.2);
    const Path path = bent(h, random.uniform(0.0, kTurn), lean, 1.8);
    return {{bent_stem(of.wood, h, path), part(of.leaves, fronds(random, path(h) + Vec3{0.0, 0.0, h}, count, shape))},
            shape.length + 1.5 + lean,
            h + shape.length + 0.5};
}

/// Leaves from near the ground on a stem hidden in them.
modelling::Piece sapling(const Ages& of, Random& random, bool bare) {
    // Of the small kinds they are smaller too.
    const double h = random.uniform(2.6, 4.2) * std::min(1.0, of.height / 12.0);
    if (of.fronds) return palm_of(of, random, 0.7, 9, {.length = 2.0, .half_wide = 0.45, .highest = 1.35, .lowest = 0.25, .bend = 1.1});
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
    parts.push_back(stem(of.leaves, 0.0, h));
    return {std::move(parts), 3.0, h + 2.0};
}

/// Narrow, pointed and in leaf from low on: not yet the crown of its kind.
modelling::Piece young(const Ages& of, Random& random, bool bare) {
    const double h = of.height * random.uniform(0.48, 0.7);
    if (of.fronds) return palm_of(of, random, 0.75 * h, 13, {.length = 3.4, .half_wide = 0.55});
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
    parts.push_back(stem(of.leaves, 0.45 * h - 1.2, h - 0.9));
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
modelling::Piece old_in_tufts(const OldShape& s, const Ages& of, Random& random, bool bare) {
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
modelling::Piece old_spruce(const Ages& of, Random& random) {
    const double h = of.height * random.uniform(1.1, 1.3);
    const double gap = h * random.uniform(0.5, 0.62);
    const Path straight = [](double) { return Vec3{}; };
    std::vector<Part> parts{part(of.wood, turned(1.7, [=](double z) {
                                return z > 0.3 * h ? -1.0 : z < 0.7 ? 1.7 : 1.4;
                            }), true)};
    // Coarser cells are as wide as the trunk: there it ends in the needles.
    parts.push_back(inner_stem(of.wood, 0.05, h));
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
modelling::Piece dead(const Ages& of, Random& random) {
    const double h = of.height * random.uniform(0.45, 0.8);
    const double lean = h * random.uniform(0.0, 0.1);
    const Path path = bent(h, random.uniform(0.0, kTurn), lean);
    const double out = of.cones ? 1.6 : 0.55 * of.wide;
    modelling::Piece piece{{}, out + lean + 2.0, h + 3.0, h, path};
    if (of.fronds) {
        piece.parts.push_back(bent_stem(of.wood, h, path));
        return piece;
    }
    add_boughs(piece.parts, of.wood, path, h, h, {of.cones ? 5 : 4, 0.35 * h, 0.8 * h, out, 1.2}, random);
    return piece;
}

modelling::Piece stump(const Ages& of, Random& random) {
    const double h = random.uniform(1.0, 2.0) * std::clamp(of.height / 12.0, 0.75, 1.0);
    if (of.fronds) return {{stem(of.wood, 0.0, h)}, 2.5, h + 1.0};
    return {{part(of.wood, turned(1.6, [h](double z) { return z > h ? -1.0 : 1.6 - 0.25 * z; }), true, DeepMaterial::Moss, 0.8),
             stem(of.wood, 0.0, h)},
            2.5,
            h + 1.0};
}

/// A mature tree without its leaves, whose design is `out`.
modelling::Piece without_leaves(const BareTree& bare, modelling::Piece out, Random& random) {
    // Its trunk is its first part.
    const DeepMaterial wood = out.parts.front().material;
    out.parts.resize(1);
    const double top = (bare.hidden ? out.height : out.trunk) + bare.over;  // of the wood (m)
    const double trunk = bare.hidden ? top : out.trunk;
    Boughs boughs = bare.boughs;
    boughs.from *= trunk;
    boughs.to *= trunk;
    add_boughs(out.parts, wood, out.path, out.trunk, top, boughs, random);
    return out;
}

}  // namespace

modelling::Piece bare_design(PieceKind kind, Random& random) {
    const KindData* data = kind_data(kind);
    if (data == nullptr || !data->bare) {
        throw std::invalid_argument("bare_design: a kind that does not shed its leaves");
    }
    modelling::Piece design = piece_design(kind, random);
    return without_leaves(*data->bare, std::move(design), random);
}

modelling::Piece aged_design(PieceKind kind, TreeAge age, Random& random, bool bare) {
    const KindData* data = kind_data(kind);
    if (data == nullptr || !data->ages) throw std::invalid_argument("aged_design: a kind without ages");
    const Ages& of = *data->ages;
    if (bare && !sheds_leaves(kind)) throw std::invalid_argument("aged_design: a kind that does not shed its leaves");
    const auto grown = [&](double size) {
        modelling::Piece design = design_of_size(*data, size, random);
        return bare ? without_leaves(*data->bare, std::move(design), random) : design;
    };
    modelling::Piece out;
    switch (age) {
        case TreeAge::Sapling: out = sapling(of, random, bare); break;
        case TreeAge::Young: out = young(of, random, bare); break;
        case TreeAge::Mature: return grown(1.0);
        case TreeAge::Old:
            if (!of.old && !of.thinned) return grown(kMostSize);
            out = of.old ? old_in_tufts(*of.old, of, random, bare) : old_spruce(of, random);
            break;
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

}  // namespace sphorex::procgen
