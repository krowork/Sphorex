// What the parts of CellFall share.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/terrain/cell_bond.hpp"
#include "sphorex/terrain/deep_material.hpp"

#include <array>
#include <cstdint>
#include <set>

namespace sphorex::terrain::fall {

inline constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
inline constexpr auto kWater = static_cast<std::uint8_t>(DeepMaterial::Water);

[[nodiscard]] inline bool is_open(std::uint8_t contents) { return contents == kAir || contents == kWater; }
[[nodiscard]] inline bool is_light(std::uint8_t contents) { return is_foliage(static_cast<DeepMaterial>(contents)); }
[[nodiscard]] inline bool is_firm(std::uint8_t contents) { return !is_open(contents) && !is_light(contents); }
[[nodiscard]] inline bool is_wood(std::uint8_t contents) {
    const auto material = static_cast<DeepMaterial>(contents);
    return material == DeepMaterial::Bark || material == DeepMaterial::PaleBark;
}
[[nodiscard]] inline bool is_snow(std::uint8_t contents) { return contents == static_cast<std::uint8_t>(DeepMaterial::Snow); }

[[nodiscard]] inline Vec3 middle_of(const DeepBall& ball, const DeepCellId& cell) {
    return ball.quad(cell).middle() * (0.5 * (ball.boundary(cell.shell) + ball.boundary(cell.shell + 1)));
}

/// How large the ground under a cell is (m²).
[[nodiscard]] inline double area_of(const DeepBall& ball, const DeepCellId& cell) {
    const std::array<Vec3, 4> at = ball.quad(cell).at;
    const double r = ball.boundary(cell.shell);
    return 0.5 * cross(at[2] - at[0], at[3] - at[1]).length() * r * r;
}

/// The lowest first, and those alike in an order of their own.
struct Lowest {
    bool operator()(const DeepCellId& a, const DeepCellId& b) const noexcept {
        return a.shell != b.shell ? a.shell < b.shell : a < b;
    }
};
struct Highest {
    bool operator()(const DeepCellId& a, const DeepCellId& b) const noexcept {
        return a.shell != b.shell ? a.shell > b.shell : a < b;
    }
};
/// Cells to be looked at.
using Seeds = std::set<DeepCellId, Lowest>;

}  // namespace sphorex::terrain::fall
