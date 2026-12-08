# Sphorex

Sphorex is a spherical voxel engine built on octahedron-derived spherical triangles and concentric radial shells.

It is pure C++20 and uses only the standard library. It does not depend on Unreal Engine, graphics engines, windowing systems or external frameworks.

## Geometry

| Level | Cells | Description |
|---|---|---|
| Octants | 8 | Sign of (x, y, z). bit0 = x<0, bit1 = y<0, bit2 = z<0 |
| Base triangles | 48 | 6 congruent right triangles per octant (90°–60°–45°) |
| Depth `n` | 48·2ⁿ | Recursive bisection of every triangle |
| Shells | 48·2ⁿ·M | `M` radial shells between `r_min` and `R` |

**Base triangles.** Each octant is split using three kinds of point: its centre `C = normalize(±1,±1,±1)`, the axis vertices `V_i`, and the geodesic midpoints `M_ij` of its edges. The midpoints are computed with `slerp`. The result is the spherical projection of the disdyakis dodecahedron.

Triangle `t` covers the directions with `|d_i| ≥ |d_j| ≥ |d_k|`. Finding the base triangle therefore only requires comparing coordinates, with no trigonometry and no polar coordinates. This avoids singularities at the poles.

| t | 0 | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|---|
| (major, middle) | (x,y) | (y,x) | (y,z) | (z,y) | (z,x) | (x,z) |

**Bisection.** A triangle `(a, b, c)` is always split at the geodesic midpoint `m` of edge `b–c`. The children are `(m, a, b)` and `(m, c, a)`. This is the *newest vertex bisection* scheme: the new vertex becomes the apex.

In the base triangles, `a` is the right angle and `b–c` is the hypotenuse. The first split is therefore exactly along the longest edge. Every triangle keeps a counter-clockwise orientation as seen from outside.

**Radial shells.** There are two modes:

- `RadialMode::ConstantVolume`: `r_k = cbrt(r_min³ + k/M·(r_max³ − r_min³))`.
- `RadialMode::Linear`: `r_k = r_min + k/M·(r_max − r_min)`.

Shell `s` is the interval `[r_s, r_{s+1})`; the last shell includes `r_max`.

**Exact measures:**

- **Spherical area:** Van Oosterom–Strackee formula.
- **Cell volume:** `Ω·(r_o³ − r_i³)/3`.
- **Volumetric centroid:** computed from the first moment `∫ n dΩ = ½ Σ θ_e n̂_e`, a closed-form expression obtained via Stokes' theorem.

## `CellId` (uint64)

```
 63..61   60..58   57..52   51..40   39..0
 octant   base     depth    shell    path
 3 bits   3 bits   6 bits   12 bits  40 bits
```

- `path` stores the bisection path in its low `depth` bits. The most significant of those bits is the first bisection. Hence `parent = path >> 1` and `child(k) = path << 1 | k`.
- Limits: depth ≤ 40 and 4096 shells.
- Sorting by `raw()` groups cells by octant → base → depth → shell → path.
- `~0` is the invalid ID.
- `to_string()` gives a readable form, e.g. `O3.T5.D4:0110.S2`.

## Layout

```
include/sphorex/
  types.hpp         Vec3, Vec2, RadialMode
  math_geo.hpp      slerp, spherical area, SphericalTri (bisect, contains, centroids)
  cell_id.hpp       compact CellId
  grid.hpp          base triangles, locate_surface, RadialLayers, SphorexCell, SphorexGrid, point_to_cell
  mesh_builder.hpp  neutral MeshData (positions/normals/uvs/indices), surface and prism meshes, OBJ
  sphorex.hpp       umbrella header
src/sphorex/        implementations
tests/              unit tests (own micro-framework, no dependencies)
examples/           sphorex_demo: statistics + OBJ export
```

## Quick start

```cpp
#include <sphorex/sphorex.hpp>
using namespace sphorex;

SphorexGrid grid({.radius = 1.0, .r_min = 0.2, .num_shells = 8,
                  .radial_mode = RadialMode::ConstantVolume, .depth = 4});

if (auto id = grid.point_to_cell({0.3, -0.5, 0.7})) {
    SphorexCell cell = grid.cell(*id);
    double v = cell.volume();
    Vec3 c = cell.centroid();
    MeshData mesh = build_cell_mesh(cell, {.tessellation = 8});
}

// Query without building a grid:
auto id = point_to_cell({0.3, -0.5, 0.7}, /*max_depth=*/4, /*num_shells=*/8,
                        RadialMode::Linear);
```

## Building

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/examples/sphorex_demo 2 3 demo.obj
```

CMake options:

- `BUILD_TESTING` (ON by default).
- `SPHOREX_BUILD_EXAMPLES`.
- `SPHOREX_WARNINGS_AS_ERRORS`.

Without CMake:

```bash
g++ -std=c++20 -O2 -Iinclude src/sphorex/*.cpp tests/*.cpp -o sphorex_tests && ./sphorex_tests
```

## License

Sphorex is distributed under the [Apache License 2.0](LICENSE).

Copyright 2026 The Sphorex Authors.

If you redistribute Sphorex or a derivative work, you must include:

- a copy of [`LICENSE`](LICENSE);
- the [`NOTICE`](NOTICE) file, with the attributions it contains;
- a prominent notice in any files you have modified.

Sphorex has no third-party runtime dependencies: it uses only the C++ standard library.

Unless explicitly stated otherwise, any contribution submitted for inclusion in the project is licensed under the same terms (section 5 of the License).
