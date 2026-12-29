#include "sphorex/terrain/cell_bond.hpp"

#include "sphorex/terrain/deep_material.hpp"

#include <algorithm>
#include <utility>

namespace sphorex::terrain {

namespace {

bool is_open(std::uint8_t contents) {
    return contents == static_cast<std::uint8_t>(DeepMaterial::Air) ||
           contents == static_cast<std::uint8_t>(DeepMaterial::Water);
}

bool is_light(std::uint8_t contents) { return is_foliage(static_cast<DeepMaterial>(contents)); }

/// The corner of a triangle nearest to a direction.
std::size_t nearest_corner(const std::array<Vec3, 3>& corners, const Vec3& to) {
    std::size_t best = 0;
    for (std::size_t k = 1; k < 3; ++k) {
        if ((corners[k] - to).length() < (corners[best] - to).length()) best = k;
    }
    return best;
}

}  // namespace

std::uint8_t firmest(const CellFill& fill) noexcept {
    return fill.own_rest() && is_light(fill.contents) && !is_open(fill.rest) ? fill.rest : fill.contents;
}

Bond material_bond(std::uint8_t a, std::uint8_t b) noexcept {
    if (is_open(a) || is_open(b)) return Bond::None;
    return is_foliage(static_cast<DeepMaterial>(a)) == is_foliage(static_cast<DeepMaterial>(b)) ? Bond::Holds
                                                                                               : Bond::Hangs;
}

bool side_contact(CellShape a, const std::array<std::size_t, 2>& corners_a, CellShape b,
                  const std::array<std::size_t, 2>& corners_b) noexcept {
    const CellHeights ha = cell_heights(a), hb = cell_heights(b);
    // How high both fill it: straight from end to end for each plane, so of
    // heights of 0 or 1 it is the most at an end or half way.
    for (const double t : {0.0, 0.5, 1.0}) {
        const auto at = [&](const std::array<std::uint8_t, 3>& h, const std::array<std::size_t, 2>& ends) {
            return (1.0 - t) * h[ends[0]] + t * h[ends[1]];
        };
        const double top = std::min(at(ha.top, corners_a), at(hb.top, corners_b));
        const double bottom = std::max(at(ha.bottom, corners_a), at(hb.bottom, corners_b));
        if (top > bottom) return true;
    }
    return false;
}

bool within_shape(const DeepBall& ball, const DeepCellId& id, CellShape shape, const Vec3& point) {
    const SphericalTri t = ball.triangle(id);
    const double r = point.length();
    const double inner = ball.boundary(id.shell);
    const double h = (r - inner) / (ball.boundary(id.shell + 1) - inner);
    // Where the point lies in the triangle, from differences of its corners
    // (which are 1e-7 apart on the Earth): its weights for b and c.
    const Vec3 e1 = t.b - t.a, e2 = t.c - t.a, q = point / r - t.a;
    const double d11 = dot(e1, e1), d12 = dot(e1, e2), d22 = dot(e2, e2);
    const double q1 = dot(q, e1), q2 = dot(q, e2);
    const double det = d11 * d22 - d12 * d12;
    const double wb = (d22 * q1 - d12 * q2) / det;
    const double wc = (d11 * q2 - d12 * q1) / det;
    const std::array<double, 3> w{1.0 - wb - wc, wb, wc};
    const CellHeights heights = cell_heights(shape);
    double bottom = 0.0, top = 0.0;
    for (std::size_t k = 0; k < 3; ++k) {
        bottom += w[k] * heights.bottom[k];
        top += w[k] * heights.top[k];
    }
    return h >= bottom && h <= top;
}

Bond cell_bond(const DeepBall& ball, const DeepCellId& a, const CellFill& in_a, const DeepCellId& b,
               const CellFill& in_b) {
    // Two with something firm are joined by that, not by leaves they have too.
    const bool firm = !is_light(firmest(in_a)) && !is_light(firmest(in_b));
    const Bond most = is_light(firmest(in_a)) == is_light(firmest(in_b)) ? Bond::Holds : Bond::Hangs;
    const auto bond_of = [&](std::uint8_t x, std::uint8_t y) {
        if (firm && (is_light(x) || is_light(y))) return Bond::None;
        return std::min(material_bond(x, y), most);
    };
    if (a.shell != b.shell) {
        return a.shell < b.shell ? bond_of(in_a.at_top(), in_b.at_bottom()) : bond_of(in_a.at_bottom(), in_b.at_top());
    }
    if (in_a.shape == CellShape::Normal && in_b.shape == CellShape::Normal) {
        return bond_of(in_a.contents, in_b.contents);
    }
    const SphericalTri tri_a = ball.triangle(a), tri_b = ball.triangle(b);
    const std::array<Vec3, 3> of_a{tri_a.a, tri_a.b, tri_a.c}, of_b{tri_b.a, tri_b.b, tri_b.c};
    // The corner of each that is farthest from the other's is off the side.
    std::size_t off = 0;
    double farthest = -1.0;
    for (std::size_t k = 0; k < 3; ++k) {
        const double away = (of_b[nearest_corner(of_b, of_a[k])] - of_a[k]).length();
        if (away > farthest) {
            farthest = away;
            off = k;
        }
    }
    const std::array<std::size_t, 2> ends_a{(off + 1) % 3, (off + 2) % 3};
    const std::array<std::size_t, 2> ends_b{nearest_corner(of_b, of_a[ends_a[0]]),
                                            nearest_corner(of_b, of_a[ends_a[1]])};
    const auto parts = [](const CellFill& fill) {
        std::array<std::pair<std::uint8_t, CellShape>, 2> out{{{fill.contents, fill.shape}, {}}};
        if (fill.own_rest()) out[1] = {fill.rest, *rest(fill.shape)};
        return out;  // the second of air, without
    };
    Bond best = Bond::None;
    for (const auto& [x, shape_x] : parts(in_a)) {
        for (const auto& [y, shape_y] : parts(in_b)) {
            const Bond bond = bond_of(x, y);
            if (bond > best && side_contact(shape_x, ends_a, shape_y, ends_b)) best = bond;
        }
    }
    return best;
}

}  // namespace sphorex::terrain
