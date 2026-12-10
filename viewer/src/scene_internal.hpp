// Sphorex viewer — helpers shared by the scene sources (not part of
// scene.hpp).
#pragma once

#include "scene.hpp"

#include <array>

namespace sphorex::viewer {

constexpr std::array<char, 3> kAxisName = {'x', 'y', 'z'};

/// Fresh water: its cells freeze and thaw.
inline bool is_surface_water(procgen::CellKind kind) {
    return kind == procgen::CellKind::River || kind == procgen::CellKind::Lake || kind == procgen::CellKind::DryLake;
}

/// Prepares the clouds over the planet's columns: where each is sampled and
/// its neighbours (the cells come with update_clouds()). Reuses the previous
/// ones when they lie on the same grid.
void build_cloud_layer(Scene& scene, const Scene* previous);

}  // namespace sphorex::viewer
