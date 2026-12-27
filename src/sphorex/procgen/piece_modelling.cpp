#include "sphorex/procgen/piece_modelling.hpp"

#include <algorithm>
#include <array>
#include <cmath>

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

Part stem(DeepMaterial material, double z0, double z1, bool pointed) {
    Part out;
    out.material = material;
    out.z0 = z0;
    out.z1 = z1;
    out.pointed = pointed;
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
