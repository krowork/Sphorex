#include "sphorex/procgen/piece_modelling.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace sphorex::procgen::modelling {

using terrain::DeepMaterial;

bool Solid::holds(const Vec3& p, double out) const {
    const double m = kFlat * out;
    if (p.x < low.x - m || p.x > high.x + m || p.y < low.y - m || p.y > high.y + m || p.z < low.z - m ||
        p.z > high.z + m) {
        return false;
    }
    if (all.empty()) return field(p) >= -out;
    return std::ranges::any_of(all, [&](const Solid& s) { return s.holds(p, out); });
}

double Solid::depth(const Vec3& p) const {
    if (!all.empty()) {
        double most = -kFar;
        for (const Solid& s : all) most = std::max(most, s.depth(p));
        return most;
    }
    constexpr double kStep = 0.02;
    const double here = field(p);
    const Vec3 rise{field(p + Vec3{kStep, 0.0, 0.0}) - field(p - Vec3{kStep, 0.0, 0.0}),
                    field(p + Vec3{0.0, kStep, 0.0}) - field(p - Vec3{0.0, kStep, 0.0}),
                    field(p + Vec3{0.0, 0.0, kStep}) - field(p - Vec3{0.0, 0.0, kStep})};
    // At its very middle it does not change: there it is what it says.
    return here / std::clamp(rise.length() / (2.0 * kStep), 0.2, 1.0);
}

Solid ellipsoid(const Vec3& c, const Vec3& r) {
    const double least = std::min({r.x, r.y, r.z});
    return {[=](const Vec3& p) {
                const Vec3 q{(p.x - c.x) / r.x, (p.y - c.y) / r.y, (p.z - c.z) / r.z};
                return (1.0 - q.length()) * least;
            },
            c - r, c + r};
}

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

Path bent(double h, double angle, double lean, double early, double sway, double bows) {
    const Vec3 out = around(angle, 1.0, 0.0), side = around(angle + kTurn / 4.0, 1.0, 0.0);
    return [=](double z) {
        const double t = std::clamp(z / h, 0.0, 1.0);
        return out * (lean * (1.0 - std::pow(1.0 - t, early))) + side * (sway * std::sin(0.5 * kTurn * bows * t));
    };
}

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

Solid conifer(Random& random, double z0, double z1, double wide, const BoughShape& shape) {
    constexpr double kHalfThick = 0.2, kFold = 0.35, kTwigM = 0.8;
    constexpr double kLeader = 0.32;  // the radius of the shoot at the top
    // The lowest leave the trunk as much higher as they hang.
    const double low = z0 + std::min(0.75 * shape.droop * wide, 0.3 * (z1 - z0)), tall = z1 - low;
    const auto reach_at = [=](double z) {
        const double down = std::clamp((z1 - z) / tall, 0.0, 1.0);
        // The lowest, in the shade of the others, are a little shorter.
        return (0.35 + (wide - 0.35) * std::pow(down, 0.85)) * (1.0 - 0.15 * std::max(0.0, down - 0.85) / 0.15);
    };
    std::vector<Solid> out;
    // Closed round the trunk, and drawn out to a point.
    Solid heart([=](const Vec3& p) {
        if (p.z < low - 0.3 || p.z > z1) return -1.0;
        const double radius = std::max(shape.heart * reach_at(p.z), std::min(kLeader, 0.12 + 0.2 * (z1 - p.z)));
        return radius - std::hypot(p.x, p.y);
    }, std::max(kLeader, shape.heart * wide));
    heart.low.z = low - 0.3;
    heart.high.z = z1;
    out.push_back(std::move(heart));
    double turn = random.uniform(0.0, kTurn);
    // In whorls, closer to each other towards the top.
    for (double z = low; z < z1 - 0.7;) {
        const double here = reach_at(z), down = (z1 - z) / tall;
        const int count = std::max(5, static_cast<int>(std::lround(shape.boughs * std::sqrt(here / 4.0))));
        for (int i = 0; i < count; ++i) {
            const double a = turn + kTurn * (i + random.uniform(-0.22, 0.22)) / count;
            const double length = here * random.uniform(0.8, 1.1);
            const double from = z + shape.apart * random.uniform(-0.25, 0.25);
            // The young ones at the top rise, the old ones hang, with their tips up again.
            const double droop = shape.droop * (1.5 * down - 0.5) * random.uniform(0.8, 1.2);
            const double half = std::clamp(0.24 * length, 0.3, 0.85) * random.uniform(0.9, 1.1);
            const double phase = random.unit();
            const double ca = std::cos(a), sa = std::sin(a);
            const auto middle = [=](double t) { return from - droop * length * (1.5 * t - 0.65 * t * t * t); };
            const double m = half + 0.2;
            const double ends = std::min(from, middle(1.0)), most = std::max(from, middle(1.0));
            const double bow = 0.15 * std::abs(droop) * length;  // past both ends, between them
            Solid bough([=](const Vec3& p) {
                const double on = p.x * ca + p.y * sa, off = std::abs(p.y * ca - p.x * sa);
                const double t = std::clamp(on / length, 0.0, 1.0);
                // Widest past its middle, with twigs that point outwards along its edges.
                const double twig = 2.0 * std::abs(std::remainder((on - 0.6 * off) / kTwigM + phase, 1.0));
                const double edge = half * std::pow(std::sin(kTurn / 2.0 * std::pow(0.06 + 0.9 * t, 1.25)), 0.7) * (0.6 + 0.4 * twig);
                return std::min({edge - off, on, length - on, kHalfThick - std::abs(p.z - middle(t) + kFold * off)});
            }, Vec3{std::min(0.0, length * ca) - m, std::min(0.0, length * sa) - m, ends - bow - kHalfThick - kFold * half},
               Vec3{std::max(0.0, length * ca) + m, std::max(0.0, length * sa) + m, most + bow + kHalfThick});
            bough.thin = kHalfThick;
            out.push_back(std::move(bough));
        }
        turn += kTurn * (0.5 + random.uniform(-0.15, 0.15)) / count;  // over the gaps of those under them
        z += shape.apart * (0.55 + 0.45 * down);
    }
    Solid all = all_of(std::move(out));
    all.shaped = true;
    return all;
}

Solid plumes(Random& random, double z0, double z1, double wide, const std::function<double(double)>& radius,
             const PlumeShape& shape) {
    const auto reach_at = [=](double z) { return z < z0 || z > z1 ? 0.0 : std::clamp(radius(z), 0.0, wide); };
    std::vector<Solid> out;
    Solid heart([=](const Vec3& p) {
        if (p.z < z0 || p.z > z1) return -1.0;
        return std::max(shape.heart * reach_at(p.z), std::min(0.35, 0.12 + 0.25 * (z1 - p.z))) - std::hypot(p.x, p.y);
    }, std::max(0.35, shape.heart * wide));
    heart.low.z = z0;
    heart.high.z = z1;
    out.push_back(std::move(heart));
    double a = random.uniform(0.0, kTurn);
    for (double z = z0 + 0.3; z < z1 - 0.4;) {
        const double here = reach_at(z);
        // As many as cover it all round, in a spiral by the golden angle.
        const double count = std::max(3.0, kTurn * here / (1.5 * shape.thick));
        a += 2.39996 + random.uniform(-0.2, 0.2);
        const double size = random.uniform(0.7, 1.3), half = 0.5 * shape.length * size;
        const double thick = shape.thick * random.uniform(0.85, 1.15);
        const double tip_z = std::clamp(z + (shape.hang ? -half : half), z0, z1 - 0.1);
        const double foot_z = std::clamp(z + (shape.hang ? half : -half), z0, z1 - 0.1);
        // From within the heart out to the outline where it is at its middle.
        const Vec3 foot = around(a, 0.8 * shape.heart * reach_at(foot_z), foot_z);
        const Vec3 tip = around(a, std::max(0.0, here * random.uniform(0.72, 1.2) - 0.4 * thick), tip_z);
        const Vec3 way = tip - foot;
        const double length2 = std::max(1e-3, dot(way, way));
        const Vec3 round{thick, thick, thick};
        Solid plume([=](const Vec3& p) {
            const double t = std::clamp(dot(p - foot, way) / length2, 0.0, 1.0);
            // Thickest past its middle, and drawn out to its tip.
            return thick * (0.4 + 0.6 * std::pow(std::sin(kTurn / 2.0 * std::pow(0.1 + 0.9 * t, 1.3)), 0.8)) -
                   (p - foot - way * t).length();
        }, Vec3{std::min(foot.x, tip.x), std::min(foot.y, tip.y), std::min(foot.z, tip.z)} - round,
           Vec3{std::max(foot.x, tip.x), std::max(foot.y, tip.y), std::max(foot.z, tip.z)} + round);
        plume.thin = 0.7 * thick;
        out.push_back(std::move(plume));
        z += shape.apart * shape.length / count;
    }
    Solid all = all_of(std::move(out));
    all.shaped = true;
    return all;
}

Solid fronds(Random& random, const Vec3& top, int count, const FrondShape& shape) {
    constexpr int kPieces = 8;
    constexpr double kHalfThick = 0.15, kFold = 0.45, kLeafletM = 0.36;
    std::vector<Solid> out;
    out.reserve(static_cast<std::size_t>(count * kPieces) + 1);
    Solid heart = ellipsoid(top, {0.45, 0.45, 0.6});
    heart.thin = 0.45;
    out.push_back(std::move(heart));
    const double turn = random.uniform(0.0, kTurn);
    for (int i = 0; i < count; ++i) {
        // By the golden angle, the older the lower.
        const double a = turn + 2.39996 * i + random.uniform(-0.15, 0.15);
        const double age = (i + 0.5) / count;
        const double rise = shape.highest + (shape.lowest - shape.highest) * age + random.uniform(-0.1, 0.1);
        const double length = shape.length * random.uniform(0.88, 1.08);
        const double bend = shape.bend * random.uniform(0.85, 1.15);
        const Vec3 side = around(a + kTurn / 4.0, 1.0, 0.0);
        const double step = length / kPieces;
        Vec3 from = top;
        for (int k = 0; k < kPieces; ++k) {
            const double angle = std::max(-1.45, rise - bend * (k + 0.5) / kPieces);
            const Vec3 along = around(a, std::cos(angle), std::sin(angle));
            const Vec3 over = around(a, -std::sin(angle), std::cos(angle));
            const double start = k * step, wide = shape.half_wide;
            const Vec3 at = from, to = from + along * step;
            const double m = wide + 0.2;
            Solid blade([=](const Vec3& p) {
                const Vec3 d = p - at;
                const double on = dot(d, along), off = std::abs(dot(d, side));
                const double t = std::clamp((start + on) / length, 0.0, 1.0);
                // Narrow at its foot, widest before its middle, drawn out to its tip.
                const double leaflet = std::abs(std::remainder((start + on - 0.5 * off) / kLeafletM, 1.0)) * 2.0;
                const double half = wide * std::pow(std::sin(kTurn / 2.0 * std::pow(0.03 + 0.94 * t, 0.75)), 0.7) *
                                    (0.72 + 0.28 * leaflet);
                const double ends = std::min(on, step - on) + 0.12;
                // Made thicker for its cells, it widens but little.
                return std::min({4.0 * (half - off), ends, kHalfThick - std::abs(dot(d, over) + kFold * off)});
            }, Vec3{std::min(at.x, to.x) - m, std::min(at.y, to.y) - m, std::min(at.z, to.z) - m},
               Vec3{std::max(at.x, to.x) + m, std::max(at.y, to.y) + m, std::max(at.z, to.z) + m});
            blade.thin = kHalfThick;
            out.push_back(std::move(blade));
            from = to;
        }
    }
    Solid all = all_of(std::move(out));
    all.shaped = true;
    return all;
}

namespace {

/// A solid with its box drawn in to where it is, for those that say little of it.
Solid drawn_in(Solid s, double reach, double height) {
    constexpr double kStep = 0.25;
    s.low = {std::max(s.low.x, -reach), std::max(s.low.y, -reach), std::max(s.low.z, 0.0)};
    s.high = {std::min(s.high.x, reach), std::min(s.high.y, reach), std::min(s.high.z, height)};
    const auto any_at = [&](double z) {
        for (double x = s.low.x; x <= s.high.x; x += kStep) {
            for (double y = s.low.y; y <= s.high.y; y += kStep) {
                if (s.field({x, y, z}) >= 0.0) return true;
            }
        }
        return false;
    };
    while (s.low.z < s.high.z && !any_at(s.low.z)) s.low.z += kStep;
    while (s.high.z > s.low.z && !any_at(s.high.z)) s.high.z -= kStep;
    s.low.z = std::max(0.0, s.low.z - kStep);
    s.high.z += kStep;
    return s;
}

}  // namespace

Solid leafy(const Solid& smooth, const Piece& tree, std::uint64_t seed) {
    constexpr double kAcrossM = 1.7, kUpM = 1.3;  // from one clump to the next
    constexpr double kFlatClump = 0.8;            // as high as wide
    constexpr double kCoreM = 1.8;                // closed deeper than this
    constexpr double kLeastM = 0.6;               // the radius of the smallest
    std::vector<Solid> out, outline;
    const auto sort = [&](const auto& self, const Solid& s) -> void {
        if (s.shaped) out.push_back(s);
        else if (s.all.empty()) outline.push_back(drawn_in(s, tree.reach, tree.height));
        else for (const Solid& each : s.all) self(self, each);
    };
    sort(sort, smooth);
    if (outline.empty()) return smooth;
    const Solid crown = all_of(outline);
    Random random(derive_seed(seed, 78));

    struct Clump {
        Vec3 at;
        double radius;
        bool held;  ///< joined to the rest
    };
    std::vector<Clump> clumps;
    // One in the middle of each part of it, where most boughs end: those hold
    // the others.
    const auto on_wood = [&](const Vec3& p) {
        return std::ranges::any_of(tree.parts, [&](const Part& part) {
            if (terrain::is_foliage(part.material)) return false;
            if (part.solid) return part.solid.holds(p, 0.4);
            const Vec3 middle = part.path ? part.path(std::max(0.0, p.z)) : Vec3{};
            return p.z > part.z0 && p.z < part.z1 + 0.4 && std::hypot(p.x - middle.x, p.y - middle.y) < 0.5 * kStemM + 0.4;
        });
    };
    for (const Solid& s : outline) {
        const Vec3 middle = (s.low + s.high) * 0.5;
        const double in = crown.depth(middle);
        clumps.push_back({middle, std::clamp(in, kLeastM, 1.2), on_wood(middle)});
    }
    if (std::ranges::none_of(clumps, &Clump::held)) clumps.front().held = true;
    const auto uphill = [&](const Vec3& p) {
        constexpr double kStep = 0.05;
        return Vec3{crown.depth(p + Vec3{kStep, 0.0, 0.0}) - crown.depth(p - Vec3{kStep, 0.0, 0.0}),
                    crown.depth(p + Vec3{0.0, kStep, 0.0}) - crown.depth(p - Vec3{0.0, kStep, 0.0}),
                    crown.depth(p + Vec3{0.0, 0.0, kStep}) - crown.depth(p - Vec3{0.0, 0.0, kStep})};
    };
    for (double z = crown.low.z; z < crown.high.z + kUpM; z += kUpM) {
        for (double y = crown.low.y; y < crown.high.y + kAcrossM; y += kAcrossM) {
            for (double x = crown.low.x; x < crown.high.x + kAcrossM; x += kAcrossM) {
                Vec3 p{x + kAcrossM * random.uniform(-0.35, 0.35), y + kAcrossM * random.uniform(-0.35, 0.35),
                       z + kUpM * random.uniform(-0.35, 0.35)};
                const double wanted = random.uniform(0.9, 1.35);
                const bool gap = random.unit() < 0.24;
                double in = crown.depth(p);
                if (gap || in < 0.1 || in > kCoreM + 0.4) continue;
                // Far enough in for the outline to go through it.
                for (int i = 0; i < 4 && in < 0.7 * wanted; ++i) {
                    const Vec3 way = uphill(p);
                    if (way.length() < 1e-6) break;
                    const Vec3 next = p + way.normalized() * (0.7 * wanted - in);
                    const double there = crown.depth(next);
                    if (there <= in) break;
                    p = next;
                    in = there;
                }
                const double radius = std::min(wanted, in / 0.7);
                if (radius < kLeastM) continue;
                if (std::ranges::any_of(clumps, [&](const Clump& c) { return (c.at - p).length() < 0.75 * kUpM; })) continue;
                clumps.push_back({p, radius, false});
            }
        }
    }
    // From those held on, the nearest first: what does not overlap them hangs
    // from the nearest by a twig in leaf.
    std::vector<double> gap(clumps.size(), kFar);
    std::vector<std::size_t> nearest(clumps.size(), 0);
    const auto look_from = [&](std::size_t i) {
        for (std::size_t j = 0; j < clumps.size(); ++j) {
            if (clumps[j].held) continue;
            const double between = (clumps[j].at - clumps[i].at).length() - kFlatClump * (clumps[i].radius + clumps[j].radius);
            if (between < gap[j]) {
                gap[j] = between;
                nearest[j] = i;
            }
        }
    };
    for (std::size_t i = 0; i < clumps.size(); ++i) {
        if (clumps[i].held) look_from(i);
    }
    for (;;) {
        std::size_t next = clumps.size();
        for (std::size_t j = 0; j < clumps.size(); ++j) {
            if (!clumps[j].held && (next == clumps.size() || gap[j] < gap[next])) next = j;
        }
        if (next == clumps.size()) break;
        clumps[next].held = true;
        if (gap[next] > -0.35) {
            Solid twig = rod(clumps[nearest[next]].at, clumps[next].at, 0.35, 0.35);
            twig.thin = 0.35;
            out.push_back(std::move(twig));
        }
        look_from(next);
    }
    // Their surface is a little uneven, by less than two of the finest cells.
    const Vec3 phase{random.uniform(0.0, kTurn), random.uniform(0.0, kTurn), random.uniform(0.0, kTurn)};
    for (const Clump& c : clumps) {
        const double r = c.radius, high = kFlatClump * r;
        const Vec3 at = c.at, most{r + 0.2, r + 0.2, high + 0.2};
        out.push_back(Solid([=](const Vec3& p) {
            const double x = (p.x - at.x) / r, y = (p.y - at.y) / r, z = (p.z - at.z) / high;
            const double in = (1.0 - std::sqrt(x * x + y * y + z * z)) * high;
            if (std::abs(in) > 0.15) return in;
            return in + 0.14 * std::sin(6.1 * p.x + 2.3 * p.z + phase.x) * std::sin(5.7 * p.y - 1.9 * p.x + phase.y) +
                   0.05 * std::sin(9.7 * p.z + 3.1 * p.y + phase.z);
        }, at - most, at + most));
    }
    for (const Solid& s : outline) {
        out.push_back(Solid([field = s.field](const Vec3& p) { return field(p) - kCoreM; }, s.low, s.high));
    }
    return all_of(std::move(out));
}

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

Part stem(DeepMaterial material, double z0, double z1) {
    Part out;
    out.material = material;
    out.z0 = z0;
    out.z1 = z1;
    out.rooted = z0 == 0.0;
    return out;
}

Part inner_stem(DeepMaterial material, double z0, double z1) {
    Part out = stem(material, z0, z1);
    out.inner = true;
    return out;
}

Part bent_stem(DeepMaterial material, double z1, Path path, bool fork) {
    Part out = stem(material, 0.0, z1);
    out.path = std::move(path);
    out.fork = fork;
    return out;
}

Part part(DeepMaterial material, Solid solid, bool rooted, std::optional<DeepMaterial> cap, double cap_share) {
    Part out;
    out.material = material;
    out.solid = std::move(solid);
    out.rooted = rooted;
    out.cap = cap;
    out.cap_share = cap_share;
    return out;
}

}  // namespace sphorex::procgen::modelling
