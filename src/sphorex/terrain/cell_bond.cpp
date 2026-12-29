#include "sphorex/terrain/cell_bond.hpp"

#include "sphorex/terrain/deep_material.hpp"

#include <algorithm>

namespace sphorex::terrain {

namespace {

bool is_open(std::uint8_t contents) {
    return contents == static_cast<std::uint8_t>(DeepMaterial::Air) ||
           contents == static_cast<std::uint8_t>(DeepMaterial::Water);
}

/// The corner of a triangle nearest to a direction.
std::size_t nearest_corner(const std::array<Vec3, 3>& corners, const Vec3& to) {
    std::size_t best = 0;
    for (std::size_t k = 1; k < 3; ++k) {
        if ((corners[k] - to).length() < (corners[best] - to).length()) best = k;
    }
    return best;
}

}  // namespace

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

Bond cell_bond(const DeepBall& ball, const DeepCellId& a, const CellFill& in_a, const DeepCellId& b,
               const CellFill& in_b) {
    const Bond bond = material_bond(in_a.contents, in_b.contents);
    if (bond == Bond::None || a.shell != b.shell) return bond;
    if (in_a.shape == CellShape::Normal && in_b.shape == CellShape::Normal) return bond;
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
    return side_contact(in_a.shape, ends_a, in_b.shape, ends_b) ? bond : Bond::None;
}

}  // namespace sphorex::terrain
