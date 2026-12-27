// Sphorex example — giant mushrooms in the temperate forests, in place of the
// oaks: a piece of one's own among the library's trees. mushroom_wood.cpp
// makes a planet with them, and viewer_mushrooms.cpp shows them in the viewer.
#pragma once

#include <sphorex/procgen.hpp>

#include <optional>

namespace mushrooms {

inline constexpr sphorex::terrain::DeepMaterial kStalk = sphorex::terrain::own_material(0);
inline constexpr sphorex::terrain::DeepMaterial kCap = sphorex::terrain::own_material(1);
inline constexpr auto kWoods = sphorex::surface::Biome::TemperateForest;

/// One of them: no two alike, by what is drawn from `random`.
inline sphorex::procgen::modelling::Piece design(sphorex::Random& random, std::optional<double>) {
    namespace m = sphorex::procgen::modelling;
    const double height = random.uniform(7.0, 11.0);
    const double wide = random.uniform(3.5, 5.0);
    const m::Path stalk = m::bent(height, random.uniform(0.0, m::kTurn), random.uniform(0.0, 1.5));
    const sphorex::Vec3 top = stalk(height) + sphorex::Vec3{0.0, 0.0, height};  // a path is flat on the ground
    m::Piece out;
    out.parts.push_back(m::bent_stem(kStalk, height, stalk));
    out.parts.push_back(m::part(kCap, m::ellipsoid(top, {wide, wide, 1.8})));
    out.reach = wide + 1.5;
    out.height = height + 2.0;
    out.trunk = height;  // also in the coarser cells
    out.path = stalk;
    return out;
}

/// The library's pieces with them.
inline sphorex::procgen::PieceCatalogue pieces() {
    using namespace sphorex::procgen;
    PieceCatalogue out;
    const PieceKind kind = out.add({.name = "mushroom 1",
                                    .design = design,
                                    .reach_m = 6.5,
                                    .height_m = 13.0,
                                    .crown = {.area_m2 = 55.0, .height_m = 9.0, .material = kCap}});
    out.remove(kWoods, PieceKind::Oak);
    out.grow(kWoods, {.kind = kind, .chance = 0.15, .habit = GrowthHabit::Wood});
    return out;
}

}  // namespace mushrooms
