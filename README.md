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
viewer/             optional raylib viewer (scene model, renderer, app, tests)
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
- `SPHOREX_BUILD_VIEWER` (OFF by default) and `SPHOREX_FETCH_RAYLIB` (ON): see [Viewer](#viewer).

Without CMake:

```bash
g++ -std=c++20 -O2 -Iinclude src/sphorex/*.cpp tests/*.cpp -o sphorex_tests && ./sphorex_tests
```

## Viewer

`viewer/` contains `sphorex_viewer`, an optional interactive 3D window for inspecting and debugging the grid. It uses [raylib](https://www.raylib.com/) and links against the core; the core library itself never depends on raylib.

It is off by default. Enable it with `SPHOREX_BUILD_VIEWER`:

```bash
cmake -S . -B build-viewer -DCMAKE_BUILD_TYPE=Release -DSPHOREX_BUILD_VIEWER=ON
cmake --build build-viewer
./build-viewer/viewer/sphorex_viewer --depth 3 --shells 4
```

If raylib 5.5 is not installed, CMake downloads it from its GitHub repository (tag `SPHOREX_RAYLIB_TAG`, default `5.5`). To forbid the download, pass `-DSPHOREX_FETCH_RAYLIB=OFF` and point `CMAKE_PREFIX_PATH` at an installed raylib.

System requirements for building raylib:

- **Linux (Debian/Ubuntu):** `sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev`.
- **Windows:** no extra packages; build with Visual Studio or MinGW.

Command-line options: `--depth n`, `--shells m`, `--linear`, `--rmin r`, `--explode e`, `--shrink s`, `--cut x|y|z`, `--color 0-6`, and `--screenshot file.png` (renders a few frames, selects the cell under the screen centre, saves the image and exits).

### Controls

| Input | Action |
|---|---|
| Left/right mouse drag, arrows | Orbit around the sphere |
| Wheel, PgUp/PgDn | Zoom |
| Left click | Select the cell under the cursor (click empty space to clear) |
| Space / Backspace | Reset camera / clear selection |
| Q / A | Bisection depth `n` up / down |
| W / S | Number of shells `M` up / down |
| R | Radial mode: constant volume ↔ linear |
| I | Inner radius `r_min`: 0 → 0.25 → 0.5 |
| E / D | Explode more / less |
| Z / X | Shrink cells more / less |
| T | Tessellation 1 → 2 → 4 → 8 |
| C (Shift+C) | Next (previous) colour mode |
| K / P | Colour by kites (triangles sharing the hypotenuse) / pairs (sharing the leg C–M) |
| 1–8, 0 | Toggle an octant / show all octants |
| H | Hemisphere cut: none, hide x>0, y>0, z>0 |
| L | Show all shells or a single shell |
| B / F / G | Toggle edges / faces / axes |
| Tab, F1 | Toggle help |
| F12 | Save a screenshot |

The left panel shows the parameters and the cell counts: `48·2ⁿ` per shell and `48·2ⁿ·M` in the volume. The right panel describes the hovered or selected cell:

- `CellId`, raw value, octant, base triangle, kite and pair;
- depth and bisection path;
- shell index and interval `[r_inner, r_outer]`;
- volume, solid angle, cap areas, angles and centroid.

It also runs a **core check**: the picked point is mapped back through the explosion and passed to `point_to_cell`, and the panel reports whether the core returns the same cell.

The scene model (`viewer/src/scene.*`) has no window dependency. Its tests (`sphorex_viewer_scene_tests`) run with `ctest` like the core tests.

## License

Sphorex is distributed under the [Apache License 2.0](LICENSE).

Copyright 2026 The Sphorex Authors.

If you redistribute Sphorex or a derivative work, you must include:

- a copy of [`LICENSE`](LICENSE);
- the [`NOTICE`](NOTICE) file, with the attributions it contains;
- a prominent notice in any files you have modified.

Sphorex has no third-party runtime dependencies: it uses only the C++ standard library.

Unless explicitly stated otherwise, any contribution submitted for inclusion in the project is licensed under the same terms (section 5 of the License).
