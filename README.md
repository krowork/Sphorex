# Sphorex

Sphorex is a spherical voxel engine built on quads derived from the octahedron, nearly squares, and concentric radial shells. It makes whole planets of cells of a metre, generated as the eye needs them.

The libraries are pure C++20 and use only the standard library: no graphics engine, windowing system or external framework.

<p align="center">
  <img src="docs/images/deep-orbit.jpg" alt="A deep planet seen from orbit: oceans, continents and clouds" width="49%">
  &nbsp;
  <img src="docs/images/deep-surface.jpg" alt="The same planet from the ground: a valley of dry grass and acacias under wooded hills" width="49%">
</p>
<p align="center"><sub>A deep planet from orbit (left) and from the ground, in a valley of dry grass (right), in the viewer.</sub></p>

It comes in these parts:

| Part | What it does |
|---|---|
| `sphorex::sphorex` | The core: the grid, cell IDs, exact measures, and the deep ball: cells of a metre on a planet, in chunks, picked for an eye and meshed |
| `sphorex::terrain` | Procedural terrain: tectonic plates, relief and sea; the deep planet's ground, its caves, rivers and lakes, and its edits |
| `sphorex::star` | The star seen from the planet: orbit, spin and starlight at any time; and its moon, with its true phases and eclipses |
| `sphorex::climate` | The climate of a terrain under its star: seasons, sea ice, winds and rain |
| `sphorex::clouds` | The clouds, and the climate solved under them |
| `sphorex::surface` | What the climate leaves on the ground: ice ages, rivers, lakes and biomes |
| `sphorex::procgen` | Whole planets from one set of parameters, and what a deep planet takes from them: its climate, biomes and rivers |
| `sphorex_viewer` | Optional window onto a deep planet, to fly over, walk on and dig (uses [raylib](https://www.raylib.com/)) |

This page is an overview. The [reference](docs/REFERENCE.md) covers the geometry, the models with their parameters, and the viewer in detail.

## Quick start

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build -j8 --output-on-failure
```

It needs CMake 3.20 and a C++20 compiler. The [reference](docs/building.md) lists the CMake options and how to build without CMake.

## The grid

- The sphere is split into 48 congruent right triangles, 6 per octant. Each level of depth bisects every triangle.
- Every two triangles that share their longest edge are a quad, nearly a square, so depth `n` has 24·2ⁿ quads per shell. Everything is made of them: the cells of a metre of the deep planets, blocks in chunks of 64 × 64 × 32, the climate, the plates, the rivers and lakes, and the places of the trees.
- Finding the base triangle of a point only compares coordinates: there are no polar coordinates and no singularities at the poles.
- Areas and centroids are closed-form expressions.
- A `DeepBall` fills the whole ball, down to its centre, with cells about as thick as they are wide: shells of one thickness whose depth drops by one each time the radius shrinks by √2, to a core of 24 pyramids at depth 0. At depth 45 it gives the Earth cells of 0.9 m: 7.1 million shells, nothing kept per cell, addressed by a `DeepCellId` and worked on in chunks at every level of detail.
- A `ChunkSelection` picks the chunks an eye needs, finer near it and coarser far away, and `build_chunk_mesh` gives the faces between their contents.

More in [Geometry](docs/grid.md#geometry).

## Procedural planets

`sphorex::terrain`, `sphorex::star`, `sphorex::climate`, `sphorex::clouds`, `sphorex::surface` and `sphorex::procgen` build a planet from a seed. Each model works on the result of the previous ones:

| Model | Class | What it gives |
|---|---|---|
| [Terrain](docs/planets/terrain.md) | `TectonicPlanet`, `ColumnPlanet`, `DeepTerrain` | Plates, mountain ranges, trenches and ridges, a movable sea, and the ground of a deep planet with its detail and caves |
| [Physics](docs/planets/physics.md) | `CellFall` | What an edit leaves without support falls, turns over, breaks and brings down what it hits, by what each material weighs and bears; explosions |
| [Star and orbit](docs/planets/star.md#star-and-orbit) | `StarSystem` | Keplerian orbit, tilted spin axis, starlight at any time and place |
| [Climate](docs/planets/climate.md#land-and-sea) | `ZonalClimate`, `ClimateMap` | Seasonal temperatures on land and sea, sea ice, snow |
| [Rain](docs/planets/climate.md#precipitation) | `Precipitation` | Winds, moisture, cloud cover, rain and snow, coupled to the climate |
| [Ice ages](docs/planets/ice-ages.md) | `Glaciation` | Ice sheets and sea level over thousands of years of orbital cycles |
| [Clouds](docs/planets/clouds.md#the-cloud-field) | `CloudField` | Clouds of ten genera, with high ice clouds over them, that drift with the wind, at any direction and time |
| [Rivers](docs/planets/rivers.md) | `Rivers`, `DeepWaters` | Snowpack, runoff, rivers, lakes and closed basins, and their beds cut into a deep planet's ground |
| [Biomes](docs/planets/biomes.md) | `Biomes` | Deserts, grasslands, forests, taiga, tundra… from the temperature and the rain |

[`build_planet_models`](docs/planets.md#the-whole-planet) runs all of them from one `PlanetConfig`, and [`build_deep_planet`](docs/planets.md#the-deep-planet) makes the deep planet on them:

```cpp
#include <sphorex/procgen.hpp>  // with the terrain, the star, the climate, the clouds and the surface
using namespace sphorex::procgen;

PlanetConfig config;
config.tectonics.seed = 42;
config.sea = sphorex::terrain::SeaLevel::ocean_fraction(0.7);
PlanetModels planet = build_planet_models(config);
DeepPlanet deep = build_deep_planet(config);  // and its ground, of cells of a metre: some 90 s without a cache
```

Every value is a [parameter](docs/planets.md#parameters) with a name, which can be set from code or from a `name = value` file without recompiling. A program can also give a planet its own [materials, ground and vegetation](docs/extending.md).

## Viewer

```bash
cmake -S . -B build-viewer -DCMAKE_BUILD_TYPE=Release -DSPHOREX_BUILD_VIEWER=ON
cmake --build build-viewer
./build-viewer/viewer/sphorex_viewer --seed 7 --plates 14 --ocean 0.7
```

If raylib 5.5 is not installed, CMake downloads it. On Linux that needs a few [system packages](docs/viewer.md#viewer).

The eye starts on the ground. The mouse looks around, `Esc` shows the on-screen controls and frees the cursor to click them, `W` `A` `S` `D` move, `G` switches between flying and walking, `O` goes to orbit and back (there, dragging with the left button turns the planet, a click flies down to stand where it was, and `M` lays maps of the climate over it: the temperature, the rain, the clouds, the winds and the sea's currents), `I` goes to an isometric view and back (from over the clouds down through them to the trees, with the wheel), and the mouse's buttons dig and build. A map at the bottom right shows the ground around (`M` hides it). The wind, the rain, the rivers, the coasts, the sea and one's own steps are heard (`B` turns them off). `N` plays the music of the season under the eye, Vivaldi's Four Seasons, once `viewer/assets/fetch_music.sh` has downloaded it. The panel at the top right sets the time's speed, the sounds, the music, the frames a second (60 at most by default), the water and the air, the detail and the terrain. A [theme](docs/themes.md) (`--theme autumn`) gives it other colours, textures and sounds: a folder with a text file, which anyone can make and share. See the [command line](docs/viewer.md#command-line) and [the deep planet](docs/deep-planet.md).

<p align="center">
  <img src="docs/images/orbit-spin.gif" alt="The planet from orbit turning under its star" width="32%">
  <img src="docs/images/day-coast.gif" alt="A day over a tropical forest, from night to night" width="32%">
  <img src="docs/images/landing.gif" alt="A flight down from orbit to a river winding through a forest" width="32%">
</p>
<p align="center"><sub>From orbit, a day over a tropical forest, and a flight down from orbit to a river. More in the <a href="docs/deep-planet.md">reference</a>.</sub></p>

<p align="center">
  <img src="docs/images/map-wind.gif" alt="Tracers drifting along the winds over the planet seen from orbit" width="32%">
  <img src="docs/images/map-currents.gif" alt="Tracers drifting along the gyres of the oceans" width="32%">
  <img src="docs/images/walk.gif" alt="A walk on foot along a valley of dry grass" width="32%">
</p>
<p align="center"><sub>The winds and the sea's currents from orbit (<code>M</code>; see the <a href="docs/viewer.md#maps-of-the-climate">maps of the climate</a>), and a walk on the surface.</sub></p>

## Repository layout

| Folder | Contents |
|---|---|
| `include/sphorex/`, `src/sphorex/` | The core, with the planets in `terrain/`, `star/`, `climate/`, `clouds/`, `surface/` and `procgen/` ([file by file](docs/grid.md#layout)) |
| `viewer/` | The viewer, its shaders and its tests ([by layer](docs/viewer.md#viewer-sources)) |
| `examples/` | `lava_planet.cpp`, `mushroom_wood.cpp`: planets with a ground and trees of one's own, and `viewer_mushrooms.cpp` in the viewer ([Extending](docs/extending.md)); `deep.params`: every parameter of a deep planet at its default |
| `tests/` | Unit tests, without dependencies |
| `docs/` | The reference, the images, `make_images.sh`, which takes them again with the viewer, and `make_diagrams.py`, which draws the diagrams |

## License

Sphorex is distributed under the [Apache License 2.0](LICENSE).

Copyright 2026 The Sphorex Authors.

If you redistribute Sphorex or a derivative work, you must include:

- a copy of [`LICENSE`](LICENSE);
- the [`NOTICE`](NOTICE) file, with the attributions it contains;
- a prominent notice in any files you have modified.

The Sphorex libraries have no third-party runtime dependencies: they use only the C++ standard library. The optional viewer uses raylib.

Unless explicitly stated otherwise, any contribution submitted for inclusion in the project is licensed under the same terms (section 5 of the License).
