// Sphorex — umbrella header.
#pragma once

// Base: vectors, spherical geometry, hashing, indices, progress and threads.
#include "sphorex/index.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/progress.hpp"
#include "sphorex/random.hpp"
#include "sphorex/types.hpp"
#include "sphorex/work_pool.hpp"

// Grid: the sphere's quads, its columns and what an eye sees of them.
#include "sphorex/cell_id.hpp"
#include "sphorex/grid.hpp"
#include "sphorex/sphere_field.hpp"
#include "sphorex/view.hpp"

// Deep: the ball of cells of a metre, its chunks, their choice and meshes.
#include "sphorex/ball_layout.hpp"
#include "sphorex/deep_ball.hpp"
#include "sphorex/quad_grid.hpp"
#include "sphorex/deep_mesh.hpp"
#include "sphorex/deep_ray.hpp"
#include "sphorex/deep_view.hpp"

namespace sphorex {

inline constexpr int kVersionMajor = 0;
inline constexpr int kVersionMinor = 1;
inline constexpr int kVersionPatch = 0;

}  // namespace sphorex
