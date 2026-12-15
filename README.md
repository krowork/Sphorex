# Sphorex

Sphorex is a spherical voxel engine built on octahedron-derived spherical triangles and concentric radial shells.

The libraries are pure C++20 and use only the standard library: no graphics engine, windowing system or external framework.

<p align="center">
  <img src="docs/images/planet.png" alt="Procedural planet built from Sphorex cells: oceans, rivers, sea ice and snowy highlands" width="45%">
  &nbsp;
  <img src="docs/images/grid-exploded.png" alt="Exploded view of the grid: 48 base triangles bisected twice, four radial shells, one hemisphere cut away" width="39%">
</p>
<p align="center"><sub>Left: a procedural planet (<code>sphorex::procgen</code>, depth 9, without its clouds). Right: depth 2 with 4 shells, exploded and cut along x.</sub></p>

It comes in these parts:

| Part | What it does |
|---|---|
| `sphorex::sphorex` | The core: the grid, cell IDs, point location, exact measures and meshes |
| `sphorex::terrain` | Procedural terrain: tectonic plates, relief and sea |
| `sphorex::star` | The star seen from the planet: orbit, spin and starlight at any time; and its moon, with its true phases and eclipses |
| `sphorex::climate` | The climate of a terrain under its star: seasons, sea ice, winds and rain |
| `sphorex::clouds` | The clouds, and the climate solved under them |
| `sphorex::surface` | What the climate leaves on the ground: ice ages, rivers, lakes and biomes |
| `sphorex::procgen` | Whole planets: terrain, star, climate, clouds and surface from one set of parameters, cell by cell |
| `sphorex_viewer` | Optional interactive 3D viewer (uses [raylib](https://www.raylib.com/)) |

This page is an overview. The [reference](docs/REFERENCE.md) covers the geometry, the models with their parameters, and the viewer in detail.

## Quick start

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build -j8 --output-on-failure
./build/examples/sphorex_demo 2 3 demo.obj   # depth, shells, OBJ output
```

It needs CMake 3.20 and a C++20 compiler. The [reference](docs/REFERENCE.md#building) lists the CMake options and how to build without CMake.

```cpp
#include <sphorex/sphorex.hpp>
using namespace sphorex;

Grid grid({.radius = 1.0, .r_min = 0.2, .num_shells = 8,
          .radial_mode = RadialMode::ConstantVolume, .depth = 4});

if (auto id = grid.point_to_cell({0.3, -0.5, 0.7})) {
    VolumeCell cell = grid.cell(*id);
    double v = cell.volume();
    Vec3 c = cell.centroid();
    MeshData mesh = build_cell_mesh(cell, {.tessellation = 8});
}
```

## The grid

- The sphere is split into 48 congruent right triangles, 6 per octant. Each level of depth bisects every triangle, so depth `n` has 48·2ⁿ triangles per shell.
- `M` radial shells, of constant volume or constant thickness, turn each triangle into a column of `M` cells.
- Finding the base triangle of a point only compares coordinates: there are no polar coordinates and no singularities at the poles.
- Areas, volumes and centroids are closed-form expressions.
- `BallGrid` fills the whole ball, down to its centre, with cells about as thick as they are wide: shells of one thickness whose depth drops by one each time the radius shrinks by √2, to a core of 48 pyramids at depth 0.
- A `CellId` packs octant, base triangle, depth, shell and bisection path into 64 bits (depth up to 40, up to 4096 shells).

More in [Geometry](docs/REFERENCE.md#geometry) and [`CellId`](docs/REFERENCE.md#cellid-uint64).

## Procedural planets

`sphorex::terrain`, `sphorex::star`, `sphorex::climate`, `sphorex::clouds`, `sphorex::surface` and `sphorex::procgen` build a planet out of undeformed cells, from a seed. Each model works on the result of the previous ones:

| Model | Class | What it gives |
|---|---|---|
| [Terrain](docs/REFERENCE.md#terrain) | `TectonicPlanet`, `VoxelPlanet` | Plates, mountain ranges, trenches and ridges as columns of rock, with a movable sea |
| [Star and orbit](docs/REFERENCE.md#star-and-orbit) | `StarSystem` | Keplerian orbit, tilted spin axis, starlight at any time and place |
| [Climate](docs/REFERENCE.md#land-and-sea) | `ZonalClimate`, `ClimateMap` | Seasonal temperatures on land and sea, sea ice, snow |
| [Rain](docs/REFERENCE.md#precipitation) | `Precipitation` | Winds, moisture, cloud cover, rain and snow, coupled to the climate |
| [Ice ages](docs/REFERENCE.md#ice-ages) | `Glaciation` | Ice sheets and sea level over thousands of years of orbital cycles |
| [Clouds](docs/REFERENCE.md#clouds) | `CloudField` | Clouds of ten genera, with high ice clouds over them, that drift with the wind, at any direction and time |
| [Rivers](docs/REFERENCE.md#rivers) | `Rivers` | Snowpack, runoff, rivers, lakes and closed basins |
| [Biomes](docs/REFERENCE.md#biomes) | `Biomes` | Deserts, grasslands, forests, taiga, tundra… from the temperature and the rain |
| [Cells](docs/REFERENCE.md#cells) | `PlanetCells` | What every cell holds: rock, sea, river, lake, ice, air, cloud, rain or snow |

```cpp
#include <sphorex/procgen.hpp>  // with the terrain, the star, the climate, the clouds and the surface
using namespace sphorex::terrain;
using namespace sphorex::star;
using namespace sphorex::climate;
using namespace sphorex::clouds;

TectonicPlanet tectonics({.seed = 42, .plate_count = 14, .continental_fraction = 0.3});
VoxelPlanet planet(tectonics, VoxelTerrainParams{}, SeaLevel::ocean_fraction(0.7));

StarSystem star(StarSystemParams{});
SurfaceClimate world = solve_cloudy_climate(planet, star, ClimateParams{}, PrecipitationParams{});
double t = world.map().surface_temperature(200.0, ColumnIndex{0});  // °C on day 200 in column 0
double rain = world.precipitation().annual_precipitation_m(0);        // m per year in climate cell 0
```

[`build_planet_models`](docs/REFERENCE.md#the-whole-planet) runs all of them, up to the rivers and the biomes, from one `PlanetConfig`.

<p align="center">
  <img src="docs/images/clouds.png" alt="The planet under its clouds" width="45%">
  &nbsp;
  <img src="docs/images/climate-temperature.png" alt="The planet coloured by its surface temperature" width="45%">
</p>
<p align="center"><sub>The planet above under its clouds (left) and coloured by its surface temperature on the same day (right).</sub></p>

<p align="center">
  <img src="docs/images/day.webp" alt="Animation: the planet turns once under its star while its clouds drift" width="45%">
</p>
<p align="center"><sub>One day of the planet: it turns under its star while the clouds drift with the wind.</sub></p>

Every value is a [parameter](docs/REFERENCE.md#parameters) with a name, which can be set from code or from a `name = value` file without recompiling.

## Viewer

![Sphorex viewer: depth 3 grid with 4 shells, coloured by base triangle, with a selected cell and its measures](docs/images/viewer-grid.png)

```bash
cmake -S . -B build-viewer -DCMAKE_BUILD_TYPE=Release -DSPHOREX_BUILD_VIEWER=ON
cmake --build build-viewer
./build-viewer/viewer/sphorex_viewer --depth 3 --shells 4
./build-viewer/viewer/sphorex_viewer --planet --seed 7 --plates 14 --ocean 0.7
```

If raylib 5.5 is not installed, CMake downloads it. On Linux that needs a few [system packages](docs/REFERENCE.md#viewer).

![Sphorex viewer in planet mode: the planet lit by its star, the panel sections and the selected cell](docs/images/viewer-planet.png)

Drag to orbit, use the wheel to zoom and click a cell to inspect it (on a planet, also to walk on it with WASD); `C` changes the colours. With `--planet`, the panel has sliders for the terrain, star, climate, ice age, weather and rivers, and time runs: the seasons pass, the clouds drift and the sea ice grows and melts. See the [command line](docs/REFERENCE.md#command-line) and the [controls](docs/REFERENCE.md#controls).

<p align="center">
  <img src="docs/images/surface.png" alt="The surface camera on a dry plateau in the morning, with a lake, terraced hills and clouds" width="45%">
  &nbsp;
  <img src="docs/images/surface-day.webp" alt="Animation: one day on the plateau, from before dawn to after dusk, while the clouds drift and the shadows turn" width="45%">
</p>
<p align="center"><sub>On the surface (<code>--stand -25 -135</code>): a plateau in the morning (left) and one day there, from dawn to dusk (right).</sub></p>

## Repository layout

| Folder | Contents |
|---|---|
| `include/sphorex/`, `src/sphorex/` | The core, with the planets in `terrain/`, `star/`, `climate/`, `clouds/`, `surface/` and `procgen/` ([file by file](docs/REFERENCE.md#layout)) |
| `viewer/` | The viewer, its shaders and its tests ([by layer](docs/REFERENCE.md#viewer-sources)) |
| `examples/` | `sphorex_demo`: grid statistics and OBJ export |
| `tests/` | Unit tests, without dependencies |
| `docs/` | The reference and the images |

## License

Sphorex is distributed under the [Apache License 2.0](LICENSE).

Copyright 2026 The Sphorex Authors.

If you redistribute Sphorex or a derivative work, you must include:

- a copy of [`LICENSE`](LICENSE);
- the [`NOTICE`](NOTICE) file, with the attributions it contains;
- a prominent notice in any files you have modified.

The Sphorex libraries have no third-party runtime dependencies: they use only the C++ standard library. The optional viewer uses raylib.

Unless explicitly stated otherwise, any contribution submitted for inclusion in the project is licensed under the same terms (section 5 of the License).
