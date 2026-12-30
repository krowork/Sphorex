#include "sphorex/terrain/cell_bond.hpp"

#include "sphorex/terrain/deep_material.hpp"

namespace sphorex::terrain {

namespace {

bool is_open(std::uint8_t contents) {
    return contents == static_cast<std::uint8_t>(DeepMaterial::Air) ||
           contents == static_cast<std::uint8_t>(DeepMaterial::Water);
}

}  // namespace

Bond material_bond(std::uint8_t a, std::uint8_t b) noexcept {
    if (is_open(a) || is_open(b)) return Bond::None;
    return is_foliage(static_cast<DeepMaterial>(a)) == is_foliage(static_cast<DeepMaterial>(b)) ? Bond::Holds
                                                                                               : Bond::Hangs;
}

}  // namespace sphorex::terrain
