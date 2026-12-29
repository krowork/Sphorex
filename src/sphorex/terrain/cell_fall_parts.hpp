// What the parts of CellFall share (cell_fall.cpp, cell_blow.cpp).
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/terrain/deep_material.hpp"

#include <cstdint>

namespace sphorex::terrain::fall {

inline constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
inline constexpr auto kWater = static_cast<std::uint8_t>(DeepMaterial::Water);

[[nodiscard]] inline bool is_open(std::uint8_t contents) { return contents == kAir || contents == kWater; }
[[nodiscard]] inline bool is_light(std::uint8_t contents) { return is_foliage(static_cast<DeepMaterial>(contents)); }
[[nodiscard]] inline bool is_firm(std::uint8_t contents) { return !is_open(contents) && !is_light(contents); }

[[nodiscard]] inline Vec3 middle_of(const DeepBall& ball, const DeepCellId& cell) {
    const SphericalTri t = ball.triangle(cell);
    return (t.a + t.b + t.c).normalized() * (0.5 * (ball.boundary(cell.shell) + ball.boundary(cell.shell + 1)));
}

/// How large the triangle under a cell is (m²).
[[nodiscard]] inline double area_of(const DeepBall& ball, const DeepCellId& cell) {
    const SphericalTri t = ball.triangle(cell);
    const double r = ball.boundary(cell.shell);
    return 0.5 * cross(t.b - t.a, t.c - t.a).length() * r * r;
}

}  // namespace sphorex::terrain::fall
