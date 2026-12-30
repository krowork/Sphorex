#include "sphorex/quad_grid.hpp"

#include "detail.hpp"
#include "quarter_holding.hpp"
#include "sphorex/ball_layout.hpp"
#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <vector>

namespace sphorex {

namespace {

using detail::require;

/// The quads of depth 0 or 1.
struct Bases {
    struct Half {
        std::uint8_t quad;
        std::uint8_t apex;  ///< the quad's corner the triangle's is at
    };
    std::vector<SphericalQuad> quads;
    std::vector<std::array<TrianglePath, 2>> triangles;
    std::vector<Half> halves;                             ///< of each triangle: base << depth | path
    std::vector<std::array<std::pair<std::uint8_t, std::uint8_t>, 4>> across;  ///< a quad and its edge
};

Bases make_bases(int depth) {
    // Two triangles that share a longest edge have its ends the other way
    // round; and so two quads an edge.
    using Key = std::array<double, 6>;
    const auto key = [](const Vec3& u, const Vec3& v) { return Key{u.x, u.y, u.z, v.x, v.y, v.z}; };
    Bases out;
    const int triangles = 48 << depth;
    out.halves.resize(static_cast<std::size_t>(triangles));
    const auto path_of = [&](int t) {
        return TrianglePath{static_cast<std::uint8_t>(t >> depth), static_cast<std::uint64_t>(t & ((1 << depth) - 1))};
    };
    const auto tri_of = [&](int t) {
        SphericalTri tri = base_triangle(t >> depth);
        if (depth == 1) tri = (t & 1) != 0 ? tri.bisect().second : tri.bisect().first;
        return tri;
    };
    std::map<Key, int> by_edge;
    for (int t = 0; t < triangles; ++t) {
        const SphericalTri tri = tri_of(t);
        const auto other = by_edge.find(key(tri.c, tri.b));
        if (other == by_edge.end()) {
            by_edge.emplace(key(tri.b, tri.c), t);
            continue;
        }
        const SphericalTri first = tri_of(other->second);
        const auto q = static_cast<std::uint8_t>(out.quads.size());
        out.quads.push_back({{first.a, first.b, tri.a, first.c}, 0});
        out.triangles.push_back({path_of(other->second), path_of(t)});
        out.halves[static_cast<std::size_t>(other->second)] = {q, 0};
        out.halves[static_cast<std::size_t>(t)] = {q, 2};
    }
    std::map<Key, std::pair<std::uint8_t, std::uint8_t>> sides;
    for (std::size_t q = 0; q < out.quads.size(); ++q) {
        for (int e = 0; e < 4; ++e) {
            const auto [u, v] = out.quads[q].edge(e);
            sides.emplace(key(u, v), std::pair{static_cast<std::uint8_t>(q), static_cast<std::uint8_t>(e)});
        }
    }
    out.across.resize(out.quads.size());
    for (std::size_t q = 0; q < out.quads.size(); ++q) {
        for (int e = 0; e < 4; ++e) {
            const auto [u, v] = out.quads[q].edge(e);
            out.across[q][static_cast<std::size_t>(e)] = sides.at(key(v, u));
        }
    }
    return out;
}

const Bases& bases_of(int depth) {
    static const std::array<Bases, 2> both{make_bases(0), make_bases(1)};
    return both[static_cast<std::size_t>(depth & 1)];
}

/// The bits of v, each two places from the next.
std::uint64_t spread(std::uint64_t v) {
    v = (v | v << 16) & 0x0000FFFF0000FFFFull;
    v = (v | v << 8) & 0x00FF00FF00FF00FFull;
    v = (v | v << 4) & 0x0F0F0F0F0F0F0F0Full;
    v = (v | v << 2) & 0x3333333333333333ull;
    return (v | v << 1) & 0x5555555555555555ull;
}
std::uint64_t gather(std::uint64_t v) {
    v &= 0x5555555555555555ull;
    v = (v | v >> 1) & 0x3333333333333333ull;
    v = (v | v >> 2) & 0x0F0F0F0F0F0F0F0Full;
    v = (v | v >> 4) & 0x00FF00FF00FF00FFull;
    v = (v | v >> 8) & 0x0000FFFF0000FFFFull;
    return (v | v >> 16) & 0x00000000FFFFFFFFull;
}

void require_quad(const QuadPath& quad, int depth, const char* where) {
    require(depth >= 0 && depth <= kMaxDeepDepth && quad.base < quad_bases(depth) && (quad.path >> quad_bits(depth)) == 0,
            where, "base, depth or path out of range");
}

/// What a quad is quartered by, each middle worked out when first asked for.
class Quartering {
public:
    explicit Quartering(const SphericalQuad& quad)
        : quad_(quad), middle_(geodesic_midpoint(quad.at[quad.apex + 1u], quad.at[(quad.apex + 3u) % 4])) {}

    [[nodiscard]] SphericalQuad quarter(std::uint32_t k) {
        // The edge its triangles share goes from the parent's corner to its middle.
        SphericalQuad q;
        q.at[k] = quad_.at[k];
        q.at[(k + 1) % 4] = side(k);
        q.at[(k + 2) % 4] = middle_;
        q.at[(k + 3) % 4] = side((k + 3) % 4);
        q.apex = static_cast<std::uint8_t>((k + 1) & 1u);
        return q;
    }
    [[nodiscard]] std::uint32_t corner_holding(const Vec3& dir) {
        return detail::quarter_holding(middle_, [this](std::uint32_t e) -> const Vec3& { return side(e); }, dir);
    }

private:
    /// The middle of edge `e`.
    const Vec3& side(std::uint32_t e) {
        if ((known_ >> e & 1u) == 0) {
            side_[e] = geodesic_midpoint(quad_.at[e], quad_.at[(e + 1) % 4]);
            known_ |= 1u << e;
        }
        return side_[e];
    }

    const SphericalQuad& quad_;
    Vec3 middle_;
    std::array<Vec3, 4> side_;
    std::uint32_t known_ = 0;
};

/// Of the roots t = x / (1 − x) of b·t² + m·t − a = 0 (a, b ≥ 0), the one
/// that is not negative, as x.
double share_at(double a, double b, double m) {
    const double s = std::sqrt(m * m + 4.0 * a * b);
    if (m < 0.0) return (s - m) / (s - m + 2.0 * b);
    const double under = 2.0 * a + m + s;
    return under > 0.0 ? 2.0 * a / under : 0.0;
}

}  // namespace

std::array<SphericalQuad, 4> SphericalQuad::quarters() const {
    Quartering quartering(*this);
    std::array<SphericalQuad, 4> out;
    for (std::uint32_t k = 0; k < 4; ++k) out[quad_digit(k)] = quartering.quarter(k);
    return out;
}

SphericalQuad SphericalQuad::quarter(std::uint32_t corner) const { return Quartering(*this).quarter(corner); }

std::uint32_t SphericalQuad::corner_holding(const Vec3& dir) const { return Quartering(*this).corner_holding(dir); }

Vec3 SphericalQuad::centroid() const {
    const auto [one, other] = halves();
    return (one.area_moment() + other.area_moment()).normalized();
}

SphericalQuad::Place SphericalQuad::place(const Vec3& d) const {
    // The points of the patch at one x are a segment, from edge 0 to edge 2.
    // The direction is in its plane through the centre where the triple
    // product of its ends and the direction is 0: a quadratic in x, from
    // those of the corners. They are taken on the differences to the
    // direction, which keeps their digits in the smallest quads.
    const std::array<Vec3, 4> p{at[0] - d, at[1] - d, at[2] - d, at[3] - d};
    const auto of = [&](std::size_t i, std::size_t j) { return dot(cross(p[i], p[j]), d); };
    const auto inside = [&](std::size_t i, std::size_t j) { return std::max(0.0, of(i, j)); };
    const double one = of(0, 2), other = of(1, 3);
    return {share_at(inside(3, 0), inside(1, 2), other + one), share_at(inside(0, 1), inside(2, 3), other - one)};
}

double SphericalQuad::area() const {
    const auto [one, other] = halves();
    const auto of = [](const SphericalTri& t) {
        return 2.0 * std::atan2(std::abs(detail::fine_triple(t.a, t.b, t.c)),
                                1.0 + dot(t.a, t.b) + dot(t.b, t.c) + dot(t.c, t.a));
    };
    return of(one) + of(other);
}

SphericalQuad path_quad(int base, int depth, std::uint64_t path) {
    require(depth >= 0 && depth <= kMaxDeepDepth && base >= 0 && base < quad_bases(depth) &&
                (path >> quad_bits(depth)) == 0,
            "path_quad", "base, depth or path out of range");
    SphericalQuad quad = bases_of(depth).quads[static_cast<std::size_t>(base)];
    for (int shift = quad_bits(depth) - 2; shift >= 0; shift -= 2) quad = quad.quarters()[(path >> shift) & 3u];
    return quad;
}

// Of a triangle with its apex at corner k of its quad, the triangles two
// depths finer (by their two bits) are halves of the quad's quarters: 00, of
// that at corner k, with its apex at k + 1; 11, of the same, at k + 3; 01, of
// that at k + 1, and 10, of that at k + 3, both at k.

QuadPath quad_of(const TrianglePath& triangle, int depth) {
    const int odd = depth & 1;
    require(depth >= 0 && depth <= kMaxDeepDepth && triangle.base < 48 && (triangle.path >> depth) == 0, "quad_of",
            "base, depth or path out of range");
    const int bits = quad_bits(depth);
    const Bases::Half from =
        bases_of(depth).halves[(std::size_t{triangle.base} << odd) | static_cast<std::size_t>(triangle.path >> bits)];
    QuadPath out{from.quad, 0};
    std::uint32_t apex = from.apex;
    for (int shift = bits - 2; shift >= 0; shift -= 2) {
        const auto two = static_cast<std::uint32_t>((triangle.path >> shift) & 3u);
        const std::uint32_t corner = (apex + (two == 1 ? 1 : two == 2 ? 3 : 0)) & 3u;
        apex = (apex + (two == 0 ? 1 : two == 3 ? 3 : 0)) & 3u;
        out.path = out.path << 2 | quad_digit(corner);
    }
    return out;
}

std::array<TrianglePath, 2> triangles_of(const QuadPath& quad, int depth) {
    require_quad(quad, depth, "triangles_of");
    const int bits = quad_bits(depth);
    const std::uint32_t first = bits == 0 ? 0 : (quad_corner(quad.path & 3u) + 1) & 1u;
    std::array<TrianglePath, 2> out;
    for (std::uint32_t half = 0; half < 2; ++half) {
        std::uint32_t apex = first + 2 * half;
        std::uint64_t path = 0;
        for (int shift = 0; shift < bits; shift += 2) {
            // From the finest up: which triangle of its parent it is.
            const std::uint32_t corner = quad_corner(quad.path >> shift & 3u);
            const bool last = shift + 2 >= bits;
            const std::uint32_t parity = last ? 0u : (quad_corner(quad.path >> (shift + 2) & 3u) + 1) & 1u;
            std::uint64_t two = 0;
            if ((corner & 1u) == parity) {
                two = apex == ((corner + 1) & 3u) ? 0 : 3;
                apex = corner;
            } else {
                two = corner == ((apex + 1) & 3u) ? 1 : 2;
            }
            path |= two << shift;
        }
        const TrianglePath base = bases_of(depth).triangles[quad.base][apex / 2];
        out[half] = {base.base, base.path << bits | path};
    }
    return out;
}

QuadAcross quad_across(const QuadPath& quad, int depth, int edge) {
    require_quad(quad, depth, "quad_across");
    require(edge >= 0 && edge < 4, "quad_across", "edge out of range");
    const std::uint64_t last = (std::uint64_t{1} << (quad_bits(depth) / 2)) - 1;
    std::uint64_t x = gather(quad.path), y = gather(quad.path >> 1);
    std::uint64_t along = 0;  // the edge of the base, from its first corner
    bool within = false;
    switch (edge) {
        case 0: along = x; within = y > 0; y -= within; break;
        case 1: along = y; within = x < last; x += within; break;
        case 2: along = last - x; within = y < last; y += within; break;
        default: along = last - y; within = x > 0; x -= within; break;
    }
    if (within) return {{quad.base, spread(x) | spread(y) << 1}, (edge + 2) & 3};
    const auto [base, its] = bases_of(depth).across[quad.base][static_cast<std::size_t>(edge)];
    along = last - along;  // the two go round the other way
    switch (its) {
        case 0: x = along; y = 0; break;
        case 1: x = last; y = along; break;
        case 2: x = last - along; y = last; break;
        default: x = 0; y = last - along; break;
    }
    return {{base, spread(x) | spread(y) << 1}, its};
}

QuadHolding quad_holding(const Vec3& dir_in, int depth) {
    require(depth >= 0 && depth <= kMaxDeepDepth, "quad_holding", "depth out of range");
    const Vec3 dir = dir_in.length_squared() > 0.0 ? dir_in.normalized() : Vec3{1.0, 0.0, 0.0};
    // The base, by the signs and the sizes of the coordinates and, of odd
    // depths, one bisection.
    const int base = octant_of(dir) * kTrianglesPerOctant + base_triangle_of(dir);
    auto triangle = static_cast<std::size_t>(base);
    if ((depth & 1) != 0) triangle = 2 * triangle + static_cast<std::size_t>(base_triangle(base).child_containing(dir));
    const Bases& bases = bases_of(depth);
    const std::uint8_t quad = bases.halves[triangle].quad;
    return quad_holding({{quad, 0}, bases.quads[quad]}, dir, quad_bits(depth) / 2);
}

QuadHolding quad_holding(const QuadHolding& from, const Vec3& dir, int quarterings) {
    QuadHolding out = from;
    for (int k = 0; k < quarterings; ++k) {
        Quartering quartering(out.quad);
        const std::uint32_t corner = quartering.corner_holding(dir);
        out.quad = quartering.quarter(corner);
        out.path.path = out.path.path << 2 | quad_digit(corner);
    }
    return out;
}

std::array<QuadPath, 2> quads_over(const QuadPath& quad, int from, int to) {
    require(to >= 0 && to <= from, "quads_over", "the depth is finer than the quad's");
    if (((from - to) & 1) == 0) {
        const QuadPath over{quad.base, quad.path >> (from - to)};
        return {over, over};
    }
    const std::array<TrianglePath, 2> halves = triangles_of(quad, from);
    return {quad_of({halves[0].base, halves[0].path >> (from - to)}, to),
            quad_of({halves[1].base, halves[1].path >> (from - to)}, to)};
}

std::vector<QuadHolding> quads_reached(const QuadPath& path, const SphericalQuad& quad, int from, int to) {
    std::vector<QuadHolding> out;
    if (to > from && ((to - from) & 1) == 0) {
        out.push_back({path, quad});
        for (int d = from; d < to; d += 2) {
            std::vector<QuadHolding> finer;
            finer.reserve(4 * out.size());
            for (const QuadHolding& q : out) {
                const std::array<SphericalQuad, 4> quarters = q.quad.quarters();
                for (std::size_t k = 0; k < 4; ++k) finer.push_back({{q.path.base, q.path.path << 2 | k}, quarters[k]});
            }
            out = std::move(finer);
        }
        return out;
    }
    std::vector<QuadPath> paths;
    if (to <= from) {
        for (const QuadPath& over : quads_over(path, from, to)) paths.push_back(over);
    } else {
        // Of the other parity: those of the triangles within its two.
        const int finer = to - from;
        for (const TrianglePath& half : triangles_of(path, from)) {
            for (std::uint64_t k = 0; k < (std::uint64_t{1} << finer); ++k) {
                paths.push_back(quad_of({half.base, half.path << finer | k}, to));
            }
        }
    }
    std::ranges::sort(paths);
    paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    for (const QuadPath& q : paths) out.push_back({q, path_quad(q.base, to, q.path)});
    return out;
}

}  // namespace sphorex
