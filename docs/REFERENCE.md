# Sphorex reference

How the grid, the planet models and the viewer of the deep planet work, in detail. For an overview and a quick start, see the [README](../README.md).

- [Geometry](#geometry)
- [CellId (uint64)](#cellid-uint64)
- [Layout](#layout)
- [Building](#building)
- [Procedural planets](#procedural-planets)
  - [Terrain](#terrain)
  - [Parameters](#parameters)
  - [Star and orbit](#star-and-orbit)
  - [Moon](#moon)
  - [Zonal climate](#zonal-climate)
  - [Land and sea](#land-and-sea)
  - [Sea ice](#sea-ice)
  - [Ice ages](#ice-ages)
  - [Precipitation](#precipitation)
  - [Clouds in the climate](#clouds-in-the-climate)
  - [Clouds](#clouds)
  - [Rivers](#rivers)
  - [Biomes](#biomes)
  - [The whole planet](#the-whole-planet)
  - [Threads](#threads)
- [Viewer](#viewer)
  - [Command line](#command-line)
  - [Parameter files](#parameter-files)
  - [The deep planet](#the-deep-planet)
  - [Viewer sources](#viewer-sources)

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

**The shells of a ball** (`ball_layout.hpp`). A `Grid` has one depth, so its cells widen with the radius: cells as thick as they are wide would need shells that thicken with it, and would never reach the centre. A `DeepBall` keeps its cells about the same size everywhere instead, with the layout of a `BallShells` (`shells()`: the shells' boundaries, `shell_of`, `shell_depth` and each depth's `band`). Its `M` shells are linear in `[0, R]`, all of thickness `h = R/M`, and each has its own depth (`shell_depth`): the one whose mean edge at the shell's middle radius is nearest to `h`. The depth drops by one each time the radius shrinks by √2, from `depth` in the outermost shell down to 0 in shell 0, the core `[0, h]`: 48 pyramids meeting at the centre, about as thick as their outer edges are long (1.27 to 1). `M` (`ball_shell_count`) makes the outermost shell's cells as thick as they are wide, about `1/L(depth)`, where `mean_edge_angle(n)` = `L(n)` ≈ `0.834·2^(−n/2)` is the mean edge of the triangles at depth `n` (exact up to depth 11, measured on one base triangle as all 48 are congruent, and scaled by `2^(−k/2)` beyond); `ball_depth_starts` gives the first shell of each depth.

| `depth` | 4 | 9 | 12 | 16 |
|---|---|---|---|---|
| Shells | 5 | 28 | 77 | 307 |

**Balls too fine to hold** (`deep_ball.hpp`). A planet of cells of a metre has far more than any array holds: the Earth at depth 45 has cells of 0.9 m, 7.1 million shells and 1.7·10¹⁵ cells in each of its outer shells. A `DeepBall` has those shells and depths (`ball_depth_starts`, `ball_shell_count`) down to depth 52 (`kMaxDeepDepth`), keeps nothing per cell, and addresses its cells as `DeepCellId`: base triangle, depth, a 64-bit path and a 32-bit shell (a `CellId` has 40 bits of path and 12 of shell). Each depth's shells are its band (`band`): on the Earth depth 45 reaches 1013 km down, to R/2^¼, where depth 44's edges get nearer by ratio. `locate` finds the cell holding a point, `triangle` walks a cell's triangle from its base triangle.

The cells are worked on in chunks (`ChunkKey`), of the same size at every level of detail: at level ℓ a cell is a triangle 2ℓ depths coarser (down to depth 0) over 2^ℓ shells, 2^ℓ cells of the ball wide and thick, and a chunk holds the 4096 triangles of such cells under one triangle 12 depths coarser (`kChunkColumnDepth`, or under a base triangle) over 32 cells radially (`kChunkLayers`): 131 072 cells, about 35 m across on the Earth at level 0. The shells of each band are split into chunks from the band's first shell, so a chunk never mixes depths, and the last chunk of a band may be thinner. A key is 16 bytes (base, band depth, level, triangle path, chunk of its band), as there are only so many chunks to hold at once; a cell in a chunk is a local index of 17 bits, layer × columns + column (`chunk_of`, `local_index`, `cell_at`). `geometry` gives a chunk's triangle, shells, the radii of its layers, the triangles of its columns and an origin for local positions (`ChunkGeometry::local`), which on the Earth keep a nanometre and fit in floats.

At depth 45 a triangle is 1.4·10⁻⁷ rad across, and the triple product `a·(b×c)` of its unit corners, on which areas and the sides of points rest, is 0.6 % off (50 % at depth 52). `fine_triangle_area` and `fine_contains`, and `locate`, take it on differences, `a·((b − a)×(c − a))`, off by 10⁻⁹ at depth 45 and 10⁻⁸ at depth 52. The rest of the library keeps its own formulas, so its results do not change.

A chunk of level ℓ is made of up to 8 of level ℓ − 1 (`child_chunks`: its triangle's descendants at their triangle depth, 1, 2 or 4 of them, over the two halves of its shells) and lies in one of level ℓ + 1 (`parent_chunk`); `bounds` gives its triangle and shells without its columns. A cell of a level is a `ChunkCell`, a chunk and a local index (`cell_of`, `cell_count`); it is made of up to 8 of the level under it in the same way (`child_cells`) and lies in one of the level over it (`parent_cell`), and `first_cell` gives the first cell of the ball within it.

**The chunks an eye needs** (`deep_view.hpp`). A `ChunkSelection` keeps the chunks to hold for an eye and gives, on each `update`, those that came in (the nearest first) and went out (`ChunkChanges`). It walks the chunks from the coarsest level (`kMaxChunkLevel`, one per base triangle and band) down through their children, and splits a chunk while its cells look larger than `LodSettings::pixels` from the eye, their width (the side of a square of their mean outer face) or their thickness, at the nearest the eye gets to the chunk (`chunk_distance`, from a sphere around small chunks, where `acos` keeps only some 60 m on the Earth). A chunk split in the last update stays split until its cells look smaller than `pixels / (1 + hysteresis)`, so that one on the edge does not come and go from frame to frame; chunks of level 0 are never split. A `ChunkClassifier` says which chunks are uniform without generating them, all air, all rock or all water, faces included, and those are passed over with everything in them; it must be conservative. With a `View`, what it does not see is passed over too. The chunks selected never overlap.

**The faces of a chunk** (`deep_mesh.hpp`). `build_chunk_mesh` gives a chunk's faces (`ChunkMesh`), only those between cells of different contents. A `ContentKind` says what each byte is to the eye, empty, translucent or opaque; a face between two cells, unless both are empty or both opaque (nothing would see it), belongs to the stronger (opaque over translucent over empty, then the higher byte), faces the other and carries its contents. Opaque and translucent faces are in lists apart, as the water is drawn after the rest, from both sides and blended: how much of what is behind it shows is the renderer's, `exp(−σ·d)` over the way `d` through it, from the depth of what was drawn before. A chunk is meshed alone, from its cells and those around it of its level (`ChunkHalo`: over and under each column, and across the chunk's edges, `cell_across`), so that it does not wait for its neighbours, which may be of other levels or not drawn at all. On a chunk's boundary a face is made by the chunk of the stronger cell and, if it is opaque, by the other's as well, so a neighbour passed over as uniform leaves no hole; a translucent one by its own chunk only, so that none is blended twice. Where the chunk next to it is of another level the ground lies a little higher or lower, and skirts cover the gap: along the chunk's edges a wall goes `ChunkMeshOptions::skirt_cells` (2) cells down under each opaque cell of the ground that has an opaque one across. The sea's top lies on the boundary of the layers nearest to its level, so in chunks of different levels at different heights, with a step between them through which the floor shows, as a dark line along the limb from orbit. Given the sea's radius (`ChunkMeshOptions::sea_radius`, which the deep viewer's store passes), the vertices of the translucent faces within half a cell of it are moved onto it, in chunks of cells `sea_cell_m` thick or more (4 m in the viewer: near the eye the sea is as its cells are). The columns of every chunk of a level meet the same way (`chunk_topology`, made once: which column is across each edge, and the chunk's 192 edges). Positions are floats relative to the chunk's `origin`, for an eye anywhere on a planet; a `ChunkVertex` is 16 bytes, its normal and contents packed in 32 bits. The triangles under and over the cells share their corners, with the sphere's normal there, and each wall has its own four. In each list the faces over the cells come first, then those under them, then the walls, each in the order they were made (`ChunkMesh::Caps`, with how far their planes lean from the sphere's, by the cells' size): an eye under all of a chunk sees none of those over it, and one over all of it none of those under, so the renderer leaves them out by ranges of indices, the clouds' tops from the ground and their bottoms from orbit. A chunk at the ground takes 1.4 ms to mesh: some 5 000 triangles over some 5 000 vertices, 100 to 250 KiB. `PackedCells` keeps a chunk's cells in runs, a few for each layer at the ground and one for a uniform chunk.

On the Earth at depth 45, with the ground as the only change of contents, a 1080-pixel window 60° high and 3-pixel cells, an update takes:

| Eye over the ground | 2 m | 300 m | 20 km | 20 000 km |
|---|---|---|---|---|
| Chunks in view | 1 380 | 1 398 | 684 | 56 |
| Chunks looked at | 7 256 | 7 344 | 4 360 | 2 560 |
| Time | 4.4 ms | 4.4 ms | 2.7 ms | 1.7 ms |

All round the eye, without a view, it is 12 000 chunks from 2 m up, about 800 at each level from 0 to 14; walking 100 m along the ground changes some 190 of them, and back and forth by a metre none.

**Exact measures:**

- **Spherical area:** Van Oosterom–Strackee formula.
- **Cell volume:** `Ω·(r_o³ − r_i³)/3`.
- **Volumetric centroid:** computed from the first moment `∫ n dΩ = ½ Σ θ_e n̂_e`, a closed-form expression obtained via Stokes' theorem.

**What an eye sees** (`view.hpp`). Geometry is culled in patches: `point_patch` bounds triangles by a cone from the origin, the farthest they get from it and a sphere, and `cone_patch` bounds what lies between two radii within a cone. A `View` is an eye, the four sides of its window (taken from a world-to-clip matrix) and an opaque ball around the origin: `sees(patch)` is false only when the patch lies wholly outside a side or wholly over the horizon of the ball. From afar the cells of a fine grid are smaller than a pixel: a grid of depth 12 or finer has coarse levels two depths apart down to depth 10 (`coarse_depths`, `coarse_level`), each coarse column holding the `2^shift` columns of the grid under it: it may show the mean of theirs (`coarse_means`, which leaves out the columns without a value and gives each level from the one before) or one of them (`representative`). `detail_level` picks the coarsest level whose cells stay within `kDetailPixels` (3) from a distance, given the ball's radius and the pixels a radian of the view takes (`pixels_per_radian(fovy, height)`, so a zoom asks for finer cells). It is picked for each detail patch, one of the 1536 surface triangles of depth 5 (`kDetailPatchDepth`, `detail_patch`), which holds consecutive columns at every finer level, from the nearest the eye gets to it (`nearest_distance`): fine cells under the eye, coarse ones towards the horizon. Where haze dims what is seen, a step shows that much less, and the cells may be larger (`detail_pixels(seen)`, up to ten times as large). The shells are grouped too: a level whose cells are a given width stands its heights on every `shell_stride`-th boundary, the most whose thickness stays within that width, at the boundary nearest to each (`nearest_boundary`; a run of shells, `group_shells`), so it keeps no step between neighbours that would look smaller than its cells. Nothing in it depends on how the geometry is drawn.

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
  index.hpp         ColumnIndex, MeshCellIndex: indices of one kind, apart from the other
  math_geo.hpp      slerp, spherical area, latitude, tangent frame, SphericalTri (bisect, contains, centroids)
  cell_id.hpp       compact CellId
  deep_ball.hpp     DeepBall: a ball of cells of a metre on a planet, by DeepCellId and ChunkKey; fine_triangle_area
  deep_view.hpp     ChunkSelection: the chunks of a DeepBall an eye needs, update by update
  deep_mesh.hpp     build_chunk_mesh: the faces between the contents of a chunk, with its halo and skirts; PackedCells
  ball_layout.hpp   the shells of a ball and their depths: BallShells, mean_edge_angle, ball_shell_count, ball_depth_starts, kMaxDeepDepth
  sphere_field.hpp  SphereField: a value at the vertices of one depth, read at any direction and bounded over any triangle
  grid.hpp          base triangles, locate_surface, surface_index, edge_neighbors, SurfaceTiling, SurfaceMesh, RadialLayers, VolumeCell, Grid, point_to_cell
  view.hpp          what an eye sees and how finely: Patch, View (window and horizon culling), detail_level, CoarseLevel
  random.hpp        seeded hashing and draws, the same on every platform: mix64, derive_seed, Random
  sphorex.hpp       umbrella header
  terrain.hpp       umbrella header of terrain/
  terrain/          plates, relief and sea (target sphorex::terrain)
    noise.hpp         seeded 3D gradient noise
    tectonics.hpp     random plates, boundary classification and relief
    voxel_planet.hpp  relief → rock / water / air cells, sea level, the sky above
    deep_terrain.hpp  the ground of a DeepBall, chunk by chunk and level by level: DeepTerrain, DeepMaterial, DeepSurface
    deep_waters.hpp   rivers and lakes cut into the ground of a DeepTerrain: DeepWaters
    deep_edits.hpp    edits to its cells, worked out at every level and saved chunk by chunk: DeepEdits
    chunk_store.hpp   the chunks an eye needs, generated on threads, with the edits, kept while there is room: ChunkStore
  star.hpp          umbrella header of star/
  star/             star, orbit and spin (target sphorex::star)
    star_system.hpp   the star seen from the planet: Keplerian orbit, tilted spin axis
    moon.hpp          a moon: its orbit, spin, phases and eclipses
    orbital_cycles.hpp slow drift of the orbit and the spin (Milankovitch cycles)
  climate.hpp       umbrella header of climate/
  climate/          temperatures, winds and precipitation of a terrain under its star (target sphorex::climate)
    climate.hpp       zonal energy balance climate: seasons, ice caps, ice–albedo feedback
    climate_map.hpp   the same model on the planet's surface, with land, sea and sea ice
    precipitation.hpp winds, moisture, clouds and precipitation on the climate mesh
    snow.hpp          when precipitation is snow, and how fast snow and ice melt
    surface_climate.hpp a climate and its precipitation, together
    yearly_field.hpp  a quantity of every cell of the climate mesh through the year
  clouds.hpp        umbrella header of clouds/
  clouds/           the clouds, and the climate solved under them (target sphorex::clouds)
    cloud_genera.hpp  the genera of the clouds, their heights and depths, and how they shade and warm
    cloud_params.hpp  the parameters of the clouds
    cloudy_climate.hpp the climate solved under its clouds
    clouds.hpp        the clouds as seen: a seeded pattern that drifts with the wind
  surface.hpp       umbrella header of surface/
  surface/          what the climate leaves on the ground (target sphorex::surface)
    biomes.hpp        the biome of each land column, from its temperature and its rain
    glaciation.hpp    ice ages: ice sheets on land, driven by the orbital cycles
    rivers.hpp        snowpack, runoff, rivers, lakes and closed basins on the planet's columns
  procgen.hpp       umbrella header of procgen/ and of every module under it
  procgen/          whole planets, from all of them (target sphorex::procgen)
    parameters.hpp    every parameter by name: set, load and save `name = value` files
    planet_models.hpp every model of a configuration, reusing those of a previous planet
    deep_climate.hpp  the climate of the models at any place and height, for a DeepTerrain: DeepClimate
    deep_rivers.hpp   the rivers and lakes of the models for a DeepTerrain: deep_waters()
    deep_surface.hpp  the top of the ground of a DeepTerrain from the biomes: BiomeSurface
src/sphorex/        implementations, in the same folders; the detail.hpp files hold the helpers of their sources
tests/              unit tests (own micro-framework, no dependencies)
  test_*.cpp          one file per component of the core (grid, math_geo, cell_id, deep_ball, view) and per model
  *_fixtures.hpp      what they share: random directions on the sphere, and the planets of the climate tests
examples/           deep.params: every parameter of a deep planet at its default
viewer/             optional raylib viewer of the deep planet (see Viewer sources)
  src/                the world, its weather, the app, the panel and the renderer
  shaders/            the renderer's GLSL, embedded in it at build time
  cmake/              embed_shaders.cmake, which embeds them
  tests/              tests of the world, the weather, the panel and the options, without a window
  assets/             the map of the stars, and fetch_music.sh, which downloads the music of the seasons into music/
```

## Building

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build -j8 --output-on-failure
```

Each test is a ctest test of its own (`sphorex_tests.<name>`, and `sphorex_viewer_tests.<name>` with the viewer), so `-j` runs them side by side and `-R` picks some by name; `-L sphorex_tests` runs those of one program. The programs also run on their own: `sphorex_tests [filter]` runs the tests whose name contains the filter, `--list` prints their names and `--only <name>` runs one. A new `TEST_CASE` reaches ctest when its program is built again.

CMake options:

- `BUILD_TESTING` (ON by default).
- `SPHOREX_WARNINGS_AS_ERRORS`.
- `SPHOREX_BUILD_VIEWER` (OFF by default) and `SPHOREX_FETCH_RAYLIB` (ON): see [Viewer](#viewer).

Without CMake:

```bash
g++ -std=c++20 -O2 -pthread -Iinclude src/sphorex/*.cpp src/sphorex/{terrain,star,climate,clouds,surface,procgen}/*.cpp tests/*.cpp -o sphorex_tests && ./sphorex_tests
```

## Procedural planets

Planets are six libraries on top of the core, each with its own folder, target and namespace:

| Library | Contents | On top of |
|---|---|---|
| `sphorex::terrain` | The plates, the relief and the sea | the core |
| `sphorex::star` | The star, the orbit, the spin and their slow cycles, and the moon | the core |
| `sphorex::climate` | The temperatures, the sea ice, the winds and the rain of a terrain under its star | `terrain`, `star` |
| `sphorex::clouds` | The clouds, and the climate solved under them | `climate` |
| `sphorex::surface` | What that climate leaves on the ground: the ice ages, the rivers and lakes, and the biomes | `clouds` |
| `sphorex::procgen` | The whole planet: its parameters by name, every model in order, and what a deep planet takes from them | `surface` |

Each is declared in `CMakeLists.txt` with `sphorex_add_module(name DEPENDS … SOURCES … [THREADS] [VECTORIZED])`, which gives it its alias `sphorex::name`, links its threads and lets GCC vectorize its loops; a new module is one more call, and it is installed and exported with the others.

The terrain and the star depend neither on each other nor on the climate, so each can be used alone: a terrain lit by its star only needs `sphorex::terrain` and `sphorex::star`. Linking `sphorex::procgen` brings all of them, and `<sphorex/procgen.hpp>` includes them.

They build a planet out of undeformed Sphorex cells: every surface cell is a radial column, and relief is the number of rock cells stacked in it.

Two numberings run through them, and `sphorex/index.hpp` keeps them apart. A `ColumnIndex` is a column of the planet, an element of `VoxelPlanet::columns()` and the same index in every model given per column (`ClimateMap`, `Rivers`, `Biomes`); a `MeshCellIndex` is a cell of the climate's coarser mesh (`ClimateMap::mesh()`, `YearlyField`, `Precipitation`). Each reads as its number, so it indexes vectors and compares with counts, but is made from one only explicitly (`ColumnIndex{c}`), so where `ClimateMap` takes one kind the other does not compile; `map.columns()` and `map.cells()` give them for a range-for. A field with one value per vertex of a mesh is a `VertexField`, which only the functions that interpolate between vertices take (`SurfaceMesh::at_vertices()`, `ClimateMap::column_vertex_field()`, `CloudField::at()`). Times are in days from t = 0; a year, as in `ice_age_years`, `glacial.step_years` or the moon's `node_regression_years`, is a year of the planet (`StarSystem::year_days()`), and amounts per year (precipitation, runoff, mass balance) are per year of the planet.

### Terrain

1. **Plates.** `plate_count` random centres (spread with best-candidate sampling) form a weighted spherical Voronoi diagram. Weights (`plate_size_variation`) give plates of different sizes and a noise warp (`boundary_warp`) makes the boundaries irregular. Whole plates are marked continental until their area is as close as possible to `continental_fraction`.
2. **Boundaries.** Plates do not move. Each one gets a random rotation that is only used to classify the boundary with its neighbour: convergent, divergent or transform (`transform_ratio`).
3. **Relief.** The base level depends on the crust, undulates at a large scale (`continental_variation_km`, `oceanic_variation_km`: lowlands, plateaus, shallow and deep basins) and blends across continent/ocean boundaries (`margin_width_km`). The undulation keeps elevations spread out, so every sea level floods a different share of the surface. Each boundary adds a feature that depends on the crust on both sides: collision ranges, trench + volcanic arc, trench + island arc, mid-ocean ridge (subsiding with √distance), rift valley or a low transform ridge. Every height, width and offset is a field of `ReliefParams`, in km. `speed_influence`, `feature_variability` and `roughness_km` control how uniform the result is.
4. **Voxels and sea.** `VoxelPlanet` samples each column, maps its elevation onto the grid and fills it with rock. The grid spans `[r_min, radius]` from the bottom of the relief to `sky_km` (default 12) above its top, at one scale: the relief, then the sky, whose air cells hold the clouds. By default the relief's range is fitted to the terrain (`fit_elevation_range`): the lowest column has one rock shell and the highest reaches the sky (`ground_radius()`). Set it to `false` to use a fixed `[min_elevation_km, max_elevation_km]`. The relief's exaggeration is the thickness of the band (`r_min`) and its resolution is the shell count (70 by default, about 0.4 km a shell with the sky).

   The sea can only lie on a shell boundary, so with a linear map one shell of flat ocean floor may flood several percent of the planet at once. `equalization` (0..1, default 0.5) bends the map of the relief so that its shells are spread by surface area: at 1 every shell of the relief holds the same share of the surface and the sea level can be placed in steps of it; at 0 shell counts are proportional to heights. The sky is always linear.

5. **Ground of a deep ball.** `DeepTerrain` gives the ground of a `DeepBall` at true scale, chunk by chunk and level by level, without holding the planet: its elevation over the sea level (`TectonicParams::planet_radius_km`) at a direction and a level of detail is the plates' relief and a fractal detail over it (`elevation`). The plates' relief jumps by kilometres where the plates, or the kind of boundary between them, change (up to 4.9 km within 100 m, while within a plate it rises at most 0.09 m per metre): fine enough to see, that would be a cliff kilometres high. So it is sampled at the vertices of the triangles of `tectonic_depth()`, the coarsest no wider than `tectonic_spacing_km` (15: depth 17 on the Earth, 14.7 km), and interpolated linearly within each, which turns the jumps into slopes across one triangle and loses some tens of metres of the smooth relief. The detail is a sum of octaves of gradient noise from `detail_wavelength_m` (50 km) down, each half as long and `detail_gain` (0.6) times as high as the one before, from `detail_amplitude_m` (400 m). A level keeps the octaves at least twice as long as its cells (`detail_octaves`: 15 at level 0 on the Earth, down to 3 m): the coarse levels are the fine ones with their smallest waves left out, so the ground does not move as the eye comes nearer, it only gains detail. In the mountains the detail is higher, rougher and ridged (`DeepMountainParams`, in `DeepTerrainParams::mountains`): how much of a mountain a place is, from 0 to 1, comes from what a convergent boundary raises the plates there (`TerrainSample::uplift_km`: collision ranges, volcanic and island arcs; all of it from `uplift_km`, 2 km), sampled and interpolated as their relief, so it is the same at every level. There each octave is partly (`ridges`, 0.75) 0.5 − 1.5·|noise|, sharp crests along the zeros of the noise and rounded hollows between them, each octave of a kilometre or more is `gain` (0.62) times as high as the one before, each shorter than `fine_wavelength_m` (1 km) `fine_gain` (0.45) times, and the whole detail `amplitude` (5) times as high. With `gain` over 0.5 each octave is steeper than the one before: down to the metre, with `gain` for all of them, the ground was a field of spikes, its slopes over 1 m some 33° (a tenth over 58°). With `fine_gain` under 0.5 they are about as steep at every scale: over 1 m some 9° (a tenth over 21°, a hundredth over 31°), over 30 m 8° (19°, 28°), over 300 m 6° (14°, 22°), against 5°, 2.4° and 1.2° out of them. `amplitude` 1, `ridges` 0, and `gain` and `fine_gain` as `detail_gain` leave them as the rest. Out of the mountains the ground is the same to the bit, and the bounds of a chunk widen only where it may be in them. Within a chunk each octave keeps the gradients of the cell of its lattice the last column fell in (`NoiseCells`, an octave a lane, the same noise to the bit): the long octaves are hashed once for many columns, and a chunk of level 0 takes 30% less. The octaves of a column are worked out together, four at a time with AVX2, in 2.5 times less time than one by one, and so are the middles of a chunk for its bounds, to the bit as well. The rivers' warp keeps its three noises' cells the same way (`DeepWaters::WarpCells`), and works out their octaves together too (`octaves3`), in half the time; the caves' regions keep theirs in a `NoiseCell`. `GradientNoise::fbm` and `fbm3` take their octaves together as well, from three of them (a fifth to a third less time with five to twelve). `generate` fills a chunk's cells (`ChunkCells`, a `DeepMaterial` each, or one for all): each column sampled at the middle of its triangle, each cell rock under the ground, water under the sea level and air over both, by its middle radius. But in cells 4 m thick or more (`kSeaCellM`: of level 3 and coarser on the Earth, seen from a kilometre or so on), wherever the ground is under the sea level, the highest cell whose middle is under it is water, even over a floor higher than its middle: by the middles alone a sea shallower than half a cell would be all floor and no water, and from 2 000 km up, in cells of some kilometres, so would most of the oceans, grey-brown from orbit but in the trenches. Its top stays within half a cell of the sea level, as by the middles.

   The sea is the sphere of `planet_radius_km`, and it stands at `sea_level_m` on the plates' relief (0 by default): the elevations are given over it, so the same plates can be under any sea. The relief can also be clamped to `[lowest_relief_m, highest_relief_m]`. `deep_terrain_params(tectonics, planet)` sets both as a `VoxelPlanet` of those plates has them, so the deep ball is the same planet as the one seen from orbit: the sea at `sea_level_km()` (the sea asked for, by elevation or by ocean fraction, on a shell boundary of the planet's grid) and, when its terrain does not fit the range of the relief, the relief clamped to `min_elevation_km`..`max_elevation_km`. With the default planet the sea stands at 112 m on the plates' relief and covers 68% of the surface; with an ocean fraction of 0.8, at 609 m and 80%. The planet's columns, some 200 km wide at its default depth of 7, are land or sea as the deep ground at their place is in 85% or more of it, as near the coasts they differ.

   `uniform_material` and `classify` (a `ChunkClassifier` for `ChunkSelection`, `classifier()`) tell which chunks are all rock, water or air without generating them, from bounds of the elevation over the chunk's triangle (`elevation_range`) that are never too narrow. The plates' part is linear within each triangle of `tectonic_depth()`: over a chunk within one it lies between its values at the chunk's corners, over a larger one between those at the vertices within it, and over the largest within what the parameters allow (`tectonic_range_m`: −20.0 to 14.6 km with the defaults). Each octave lies within ±`kNoiseBound` (1.05) of its amplitude and changes by at most `kNoiseSlope` (3.5) of it per wavelength (the noise reaches 1.0026 and slopes of 2.98, over 2·10⁷ points): it is taken at the middles of the chunk's triangles four depths finer and widened by as much as it can change from them. The answers are kept (`clear_classified` forgets them), as the same chunks are asked of every frame. On the Earth, from 2 m over the ground with a 1080-pixel window 60° high, some 2 600 chunks are selected in view, a fifth of them all rock or air after all; the first update takes 0.3 s and the next ones 8 ms. A chunk of level 0 takes some 8 ms to generate, and one of level 10 some 3.5 ms.


   `generate` also gives a chunk's halo (`ChunkHalo`) for meshing it: the cells over and under its columns from their own ground, and across its edges from the ground of the columns there, to the bit as their chunks have them (a band of another depth over or under a chunk, kilometres under the ground, is taken as the chunk's columns). A chunk of water within one of its cells of the sea level is not uniform, as it draws the top of the sea.    `material` gives what one cell of any level holds, to the bit as `generate` would, without the rest of its chunk (some 20 µs; `materials` shares the plates' samples and the bisections between cells near each other), and `generate` does not sample a chunk that `uniform_material` already knows.

6. **Edits.** `DeepEdits` keeps what the cells of the ball are set to (`set`), only where it differs from the terrain, so an edit back to it leaves nothing. A cell of level ℓ + 1 is made of up to 8 of level ℓ, and after an edit each level over it is worked out from the one under it: the cell holds what most of its children hold, ties going to the higher byte (rock over water over air), but only where the edits change that majority; where its children's majority with the edits is the one without them, it holds what the terrain gives it. So the levels are exactly the terrain where nothing was edited, one cell dug is not seen from a level up, and a tunnel is seen where it is at least as wide as the cells: a hollow 7 m wide is seen in cells of 2 and 4 m and not of 16 m. Working out stops at the first level that does not change, so most edits touch a level or two: digging 10 648 cells of a tunnel 6 m wide took 0.05 ms each, and 9 392 of them changed one level only. `apply` puts the edits into a chunk's cells and `classifier()` makes `ChunkSelection` descend into the chunks with an edit within, at any level, as a tunnel under the ground is in chunks the terrain gives as all rock. With a directory, the edits of each chunk are a file of their own (`l<level>-d<depth>-b<base>-g<group>-p<path>.edits`: the chunk, then its cells and contents), read the first time the chunk is asked about and written by `save`, each file whole (to a file beside it, then renamed) or removed when its edits are all undone; `ball.info` holds the ball and the terrain it is for (its radius and depth, the plates' seed, count, continental fraction and radius, the samples, the detail, the sea level, the clamp of the relief, the surface's name and that of the waters, with a hash of their shapes: not the rest of the plates' parameters, nor those of the climate), and a folder with edits of another is refused; one without edits is taken for the one asked for.

7. **Chunk store.** `ChunkStore` generates the chunks wanted on threads of its own (one fewer than the hardware's by default), with the edits in. `request` is given the chunks wanted, nearest first, in place of those asked for before, and a chunk wanted no more before its turn is not generated; `find` gives a chunk's cells once they are ready, as a shared copy that stays valid, and `take_ready` tells which became ready or changed since it was last asked. They are kept up to `capacity_bytes` (512 MiB), dropping those wanted least recently first. `set` edits through the store, which changes the chunks held at once and marks them changed. The cells are kept packed (`PackedCells`) and unpacked by `find`. With `ChunkStoreConfig::meshes` each chunk is meshed too, with its halo and the edits, and `take_ready` tells of the meshes (`find_mesh`, or `find_meshes` for many in one lock of the store; the threads pack a chunk's cells and copy its halo before they lock it, so that a frame does not wait for them); an edit changes the cells at once and has the meshes it touches made again on the threads before anything else: those of the chunks of the cells it changed and, where those cells are on a chunk's edge, of the chunks across (`neighbour_cells`), whose halo holds them. On the Earth, from 2 m over the ground with a 1080-pixel window 60° high and 11 threads:

   | Cells look at most | Chunks | Ready | Triangles | Held |
   |---|---|---|---|---|
   | 3 px | 2 558 | 3.4 s | 9.9 M | 298 MiB |
   | 6 px | 1 044 | 1.3 s | 4.0 M | 119 MiB |
   | 12 px | 559 | 0.6 s | 2.0 M | 60 MiB |

   The nearest 10 are meshed in 20 to 30 ms, and digging a cell has its mesh made again in 3 ms.
8. **Climate.** `DeepClimate` (`procgen/deep_climate.hpp`) carries the climate of a planet's models down to any place: the mean temperature of the year and half its swing between its coldest and warmest times, the precipitation and the thickness of the ice sheets, as `SphereField`s over the planet's columns. A `SphereField` has one value at each vertex of the triangles of one depth (each the mean of the cells around it, by area) and is linear within each triangle, as `SurfaceMesh::vertex_weights()` weighs it, so it is continuous; `range` bounds it over any triangle of the tiling, a chunk's too, exactly: over a finer triangle between the values at its corners, over a coarser one between those of the vertices within. The temperatures are kept at the sea level: each column's own less the lapse rate over its height and its ice (6.5 °C per km by default, `ClimateParams::lapse_rate_k_per_km`). `climate_at(dir, elevation_m)` lowers them again by the height of the ground there, so a peak a kilometre over the columns around it is 6.5 °C colder, and gives a `BiomeClimate`, whose biome (`biome_at`, `weights_at`) follows the rules of `Biomes`. The warmth over 0 °C, which the evaporation grows with, is that of a year going as a sine between the coldest and warmest times (`sinusoid_warmth`). At the land columns of a planet of depth 6, at their own heights, the biome is the column's in 92% of them and the mean temperature is 0.3 °C off: the fields are smoothed over the columns around, so the borders of the biomes run across the columns rather than along their edges.
9. **The top of the ground.** Under the air and the water, the cells are rock but for a skin at the top of the ground, which a `DeepSurface` gives place by place (`GroundLayers`): the topmost cell of ground of each column holds its `top` material and the cells under it hold its `under` one, `under_m` deep, then rock. The top layer is one cell at every level, so the ground keeps its colour as the cells grow coarser; what lies under it shows where the ground is dug or steps down. `DeepMaterial` names them all (rock, soil, sand, grass, dry grass, the floors of the temperate, tropical and cold forests, tundra, snow, ice and silt, after air, water and rock, whose numbers stay), and they are opaque but water. Without a surface the ground is rock to its top. A chunk is all rock only under its skin (`uniform_material` takes the thickness of a cell of its level and the surface's `max_under_m()` off the ground), and the layers are only asked for where a cell lies within it, so generating with them costs 7% more (8.7 ms a chunk with its halo, against 8.2). `BiomeSurface` (`procgen/deep_surface.hpp`) is the surface of a `DeepClimate`: each place takes the layers of the biome of its climate at its height:

   | Biome | Top | Under |
   |---|---|---|
   | ice | ice on the ice sheets, else snow | ice 4 m, snow 1 m |
   | tundra | tundra | soil 0.5 m |
   | cold steppe | dry grass | soil 1 m |
   | taiga | taiga floor | soil 1 m |
   | cold desert | sand | sand 1 m |
   | grassland | grass | soil 2 m |
   | temperate forest | forest floor | soil 2 m |
   | desert | sand | sand 4 m |
   | savanna | dry grass | soil 1.5 m |
   | tropical forest | jungle floor | soil 3 m |

   Up to 2 m over the sea there are beaches of sand where it thaws; the sea floor is sand down to 40 m and silt deeper. The mesh has no faces between two opaque cells (grass over soil, soil over rock), which nothing would see.
10. **Rivers and lakes.** A `DeepWaters` changes the ground of a `DeepTerrain` and puts water over it (`terrain/deep_waters.hpp`). A river is a chain of stretches, each a great circle arc with a width, a depth and the level of its water at even steps along it (`RiverStretch`): within half its width the ground is cut to a bed under the level, deepest in the middle, and filled with water to it; past the banks a valley's walls rise from the level, at `wall_slope` (0.25) at first and steeper further out, `valley_m` (500 m) and twice the river's width away; where the ground is lower than the water, a levee next to the banks holds it, raised to 0.3 m over the water and dropping at 1:1 for at most `levee_m` (30 m). A lake is a set of triangles of the tiling at a depth (`LakeArea`, a planet's columns) with a level: within them there is water wherever the ground is under it, and around them ground under it is raised to a shore that drops at `shore_slope` (0.08) for up to `shore_m` (1.5 km). Before a place is compared with the waters it is moved by a smooth noise (`warp()`: 2 km over waves of 24 km, and five octaves each half as long and 0.35 as high), so the arcs meander and the lakes' edges wander; how far it moves a point changes by at most 0.81 m a metre, so it never folds the ground over itself and `unwarp()` finds where a point of a river lies to a centimetre. At a coarse level a river narrower than a cell is three quarters of a cell wide and two cells deep, so its line of water stays as the eye goes away, up to cells of 32 m; with larger ones it is as it is, and the narrow ones are gone. The water of a river or a lake fills only the cells wholly under its level (the sea's, those whose middle is): the water of a coarse level then never stands higher than that of a finer one next to it, which would let the eye see the floor through the step. The bounds of a chunk take the waters near it (`near()`: within their reach and as far as the warp moves a point, measured from the arcs) and widen by the levels of the part of each river near it (`range()`), so the chunks along a river and under its valley walls are not taken for all rock, and the rest are as before. `elevation()` is the ground as the waters leave it and `water_level()` the surface of the water over it. The ground under a river or a lake takes the layers of a sea floor as deep.

    `deep_waters()` (`procgen/deep_rivers.hpp`) lays them out from the planet's rivers model: a stretch from the middle of each column whose annual discharge reaches `min_discharge_m3s` (100 m³/s) to its receiver's, `width_coefficient · Q^0.5` wide and `depth_coefficient · Q^0.4` deep (4 and 0.3: 100 m³/s gives 40 m and 1.9 m, the largest river of the Earth's model, 258 000 m³/s, 2 km and 44 m); its levels every `step_m` (500 m) are the ground of the terrain without waters where the meanders take the river, the lowest of its middle and of halfway to its banks, made never to rise downstream; where that ground is under the sea the river has reached it, its level is the sea's, and if land rises again past it the river starts afresh. The lakes are the model's lake columns side by side at one level, with that level on the terrain's sea. On the Earth of the defaults (grid of depth 7, columns some 440 km across) that is 1 349 stretches and 31 lakes, laid in 4 s on the machine's threads (up to 16). With a cache folder they are laid out once: they are kept in a file named by a hash of all they are laid from (the rivers model column by column, the terrain's ground at 256 places and its sea, the parameters, and the version of how they are laid out), and read back from it, the same to the bit, in under 0.05 s (5.2 MB for the Earth). A file of other waters is never taken for theirs, one that cannot be read is laid out again and written over, written whole or not at all, and a folder that cannot be written only leaves them uncached (`DeepWatersSource` says which it was). The planet's models are not kept: they take 0.6 s. A chunk by a river takes 14 ms to generate with its halo, against 8.6 without (the warp and the arcs; elsewhere nothing changes), and by a small river the viewer draws 1 885 chunks in 4.4 ms of work a frame against 1 375 in 2.6 without, as the valley takes more. Rivers run where the model's coarse columns say, so they cut through what rises between them, in valleys up to hundreds of metres deep; and as the terrain is the plates sampled more finely than the columns, a river may cross an arm of the sea and a lake may be dry or reach past its columns.
11. **Caves.** Under dry ground tunnels wind through the rock (`DeepCaveParams`, in `DeepTerrainParams::caves`; `depth_m = 0` leaves none). Three fields of noise are taken in 3D (two octaves each, of `wavelength_m`, 80 m): a cell is air where the first two are both within `radius` (0.045) of 0, the line where their zero surfaces meet, and the third, where high, makes it up to `chambers` (2) times wider. Tunnels are some 6 m across, one every 300 m or so along a line, and turn about 1% of the rock under the land into air. They are only in the regions where a field of `region_wavelength_m` (3 km) is over `region_threshold` (0.05), about two fifths of the land, narrowing to nothing at their edges; never under the sea, a river or a lake; from under a roof of `roof_m` (8 m) of rock, which they break only at the entrances (where a field of `entrance_wavelength_m`, 250 m, is over `entrance_threshold`, 0.45), down to `depth_m` (120 m), narrowing over its last tenth. The fields are taken at the points of a cubic lattice `kCaveStepM` (8 m) apart, the same for the whole ball, and interpolated within each cube: a chunk takes some hundreds of them, kept in a box around it, and a cube whose corners are all far from a tunnel is known to hold none (the fields within are between their values at the corners), so its cells are not looked at. A chunk with caves takes some 13 ms with its halo, against 7 without. Only the levels with cells up to `kCaveCellM` (2 m) thick have caves (`cave_level()`, levels 0 and 1 on the Earth at depth 45): a tunnel is a few cells wide, and seen from further it is under the ground. So a chunk is taken for all rock as before but for those of these levels within `depth_m` under the ground in a region (`caves_may_reach()`, bounded as the detail). `in_cave()` tells whether a point is in one. In the viewer, from over the ground, the chunks wholly under it are asked for after the rest: the caves come once what is seen is there.
12. **In the viewer.** `sphorex_viewer` opens a planet of cells of a metre (see [The deep planet](#the-deep-planet)).

### Parameters

Every value is a parameter. `PlanetConfig` bundles `TectonicParams`, `VoxelTerrainParams` (the grid and the vertical mapping), the `SeaLevel` and the parameters of the star, the moon, the climate, the clouds and the rivers, and each field has a dotted name (`seed`, `plate_count`, `relief.trench_depth_km`, `grid.num_shells`, `equalization`, `sea.mode`, `sea.value`, …). `set_parameter`, `load_parameters` and `save_parameters` change them by name or from a `name = value` file, without recompiling. `list_parameters` gives each with its value, its description and the models it feeds (`Affects`: terrain, sea, star, moon, climate, the clouds' genera, ice age, clouds, rivers), and `changed(a, b)` the models fed by the parameters two configurations differ in. The sea level is either an elevation (`SeaLevel::at_elevation`) or a target fraction of the surface under water (`SeaLevel::ocean_fraction`); in both cases it lands on a shell boundary. A planet (`VoxelPlanet`) is a terrain (`VoxelTerrain`), which never changes, under a sea. The terrain holds the columns, the map between elevation and radius (`radius_of`, `elevation_of`, `boundary_elevation_km`, …) and `flooded_fraction(n)`, how much a sea `n` shells high would cover; `column_at(dir)` finds the column towards a direction. Planets share it: `VoxelPlanet(terrain, sea)` puts a sea over a terrain already built, and `with_sea_level(SeaLevel)` and `with_sea_shells(n)` give the planet with its sea elsewhere, without generating or copying the terrain. `planet.terrain()` and `planet.sea()` give both halves back.

```cpp
#include <sphorex/terrain.hpp>
using namespace sphorex::terrain;

TectonicParams tp{.seed = 42, .plate_count = 14, .continental_fraction = 0.3};
TectonicPlanet tectonics(tp);

VoxelTerrainParams vp;  // depth 7, 70 linear shells in [0.85, 1], range fitted to the terrain
VoxelPlanet planet(tectonics, vp, SeaLevel::ocean_fraction(0.7));

Material m = planet.material(some_cell_id);  // Rock, Water or Air

planet = planet.with_sea_level(SeaLevel::at_elevation(-1.5));  // move the sea, same terrain
planet = planet.with_sea_shells(planet.sea_shells() + 1);      // or one shell up
double r = planet.terrain().radius_of(2.0);                     // where 2 km stands in the grid
```

### Star and orbit

`StarSystem` puts the planet on a Keplerian orbit around a star and gives it a spin axis tilted from the orbit normal, all seen from the planet: the planet stays still in its own frame (the grid frame, spin axis along +z) and the star moves across its sky. Everything is a pure function of the time in days: `star_direction(t)` is the unit vector to the star in the planet's frame, and `star_distance_au(t)`, `subsolar_latitude(t)`, `flux(t)` and `irradiance(t, dir)` follow from it. `daily_mean_irradiance(t, latitude)` averages the irradiance over one turn of the planet (polar day and night included), which is what drives seasons and climate. The star's luminosity is that of a main-sequence star of its mass (M^3.5) unless `star.luminosity_solar` gives another (0, the default, takes it from the mass). The climate is sensitive to it: to keep a planet temperate around another star, move it by the square root of the luminosity (`orbit.semi_major_axis_au`). The year comes from Kepler's third law (`semi_major_axis_au`, `star_mass_solar`), the position on the orbit from Kepler's equation, and the solar day from the sidereal day and the orbital motion. With `orbit.random = true` (the default) the eccentricity, phases, obliquity and axis azimuth are drawn from the planet's seed, bounded by `orbit.max_eccentricity` and `spin.max_obliquity_deg`; with `false` the values given are used. Its parameters are part of `PlanetConfig` (`star.*`, `orbit.*`, `spin.*`) and do not change the terrain.

```cpp
#include <sphorex/star.hpp>
using namespace sphorex::star;

StarSystemParams sp;            // Sun-like star at 1 AU
sp.random = false;
sp.obliquity_deg = 30.0;
StarSystem star(sp);
Vec3 to_star = star.star_direction(100.25);    // day 100, 6 h
double noon = star.irradiance(100.25, to_star); // W/m² where the star is at the zenith
```

### Moon

`Moon` puts a moon around the planet (the Moon by default), and nothing of what it does is made up: it follows from the bodies and their orbits. Its orbit is Keplerian, tilted `moon.inclination_deg` (0 to 90°) from the planet's orbit, and it goes round the way the planet goes round the star, or the other way with `moon.retrograde = true` (as Triton goes round Neptune), which makes the synodic month shorter than the sidereal one; and its period comes from Newton's form of the third law, with the masses of the planet and the moon worked out from their radii and densities (`planet_radius_km`, `moon.planet_density_g_cm3`, `moon.radius_km`, `moon.density_g_cm3`): 27.28 days for the Moon, as two bodies alone (the Sun's pull, which makes the real 27.32, is left out, but for the slow turns of the nodes and the periapsis, `moon.node_regression_years` and `moon.apsidal_precession_years`, which turn the other way round the pole for a retrograde moon; as the periapsis runs ahead, the moon comes back to it a little later than to the same stars, 27.51 days). It is tidally locked: it turns once per orbit at a steady rate, so it rocks a little as it goes round (libration). `position_km(t)` is where it is in the planet's frame; `phase(t)`, `illuminated_fraction(t)` and `phase_angle(t)` come from where the star really is, so the synodic month (`synodic_month_days()`) is longer than the sidereal one for a prograde moon. `starlight_on_moon(t)` is the share of the star's disc that the planet leaves seen from the moon (an eclipse of the moon), and `starlight_at(t, point)` the share that the moon leaves seen from a point of the planet (an eclipse of the star, which is annular when the star's disc is the larger); `disc_seen()` gives the overlap from the true angular sizes, the star's from `star.radius_solar` (0 = that of a main-sequence star of its mass). A moon can only be where it can stay: `moon_fate()` says `Torn` inside the Roche limit, where the planet's tides tear it apart, and `Escaped` past half the Hill sphere, where the star takes it; `build_planet_models()` then leaves it out. With `moon.random = true` (the default) its node, its periapsis and where it starts are drawn from the planet's seed. Its parameters are `moon.*` in `PlanetConfig`; it raises no tides, so they change neither the terrain nor the climate.

```cpp
Moon moon(MoonParams{}, star, 6371.0);
double lit = moon.illuminated_fraction(100.0);         // 0 = new, 1 = full
Vec3 where = moon.position_km(100.0);                   // planet's frame
double shade = moon.starlight_at(100.0, where.normalized() * 6371.0);  // < 1 in an eclipse
```

### Zonal climate

`ZonalClimate` is a seasonal one-dimensional energy balance model (Budyko–Sellers / North) driven by `daily_mean_irradiance`. Each latitude band warms with the starlight it absorbs, cools by emitting infrared (`A + B·T`; a lower `climate.olr_a_wm2` is a stronger greenhouse), stores heat in a mixed ocean layer (`climate.mixed_layer_depth_m`, which damps the seasons) and exchanges heat with its neighbours (`climate.diffusion_wm2k`). Below `climate.ice_temperature_c` a band is covered by ice, whose higher albedo cools it further: this ice–albedo feedback makes the caps grow in winter and shrink in summer, and allows more than one stable climate for the same star, a partly frozen planet or a snowball, chosen by `climate.initial_temperature_c`. The model is run until one year repeats the previous one; the seasonal cycle is kept as `climate.steps_per_year` snapshots, interpolated by `temperature(t, latitude)`. `surface_temperature(t, latitude, height_km)` applies a lapse rate above the sea, and `ice_area(t)`, `permanent_ice_area()` and the per-band annual mean, minimum, maximum and ice season summarise it. The defaults are tuned for `ClimateMap`, whose sea ice must melt before the sea warms; without it the zonal model is milder (about 17 °C with Earth's orbit, with seasonal polar caps). With `climate.albedo_ice = 0.62` and `climate.olr_a_wm2 = 203.3` it gives about 14 °C and frozen poles. A tilt above about 54° gives the poles more starlight over the year than the equator, and they end up warmer. This model is an all-ocean planet. Its parameters are `climate.*` in `PlanetConfig`.

```cpp
#include <sphorex/climate.hpp>
using namespace sphorex::climate;

ZonalClimate climate(star, ClimateParams{});
double t = climate.temperature(200.0, 0.8);        // °C on day 200 at 46° N
double caps = climate.ice_area(200.0);             // share of the surface under ice
```

### Land and sea

`ClimateMap` solves the same model on the planet itself, on a coarse Sphorex mesh (the surface cells at `climate.grid_depth`, 1536 cells by default) whose cells exchange heat across their edges. Each cell mixes land and sea in the proportion of the planet's dry and flooded columns, and the difference that matters most is where the absorbed starlight goes: the sea stores it in its mixed layer (`climate.mixed_layer_depth_m`) and gives it back in winter, while land stores very little (`climate.land_heat_capacity_m`, in metres of water). Continental interiors therefore have strong seasons and the sea mild ones; with Earth's orbit, the seasonal range at mid-latitudes is nearly twice as large on land as at sea. Open sea and bare land also have their own albedo (`climate.albedo_ocean`, `climate.albedo_land`, seen from space, clouds included). Every column reads the mesh: `temperature(t, column)` interpolates linearly between the vertices of its cell, each with the mean of the cells around it (of their land for a land column, of their sea for a sea one), so there are no seams between the cells; `surface_temperature(t, column)` applies the lapse rate over its height, and `column_year(column)` gives its annual mean, range and ice season. Every term conserves energy, so the periodic state balances absorbed and emitted energy exactly. With no land and without the ice–albedo feedback it reproduces `ZonalClimate` within about a degree (with the feedback, the ice edge depends on the resolution). Changing the sea level changes the land, so the climate must be solved again; passing the previous climate as a warm start makes that much faster.

```cpp
ClimateMap map(planet, star, ClimateParams{});
double t = map.surface_temperature(200.0, column);  // °C on day 200 in a column of the planet
ClimateMap::ColumnYear y = map.column_year(column); // annual mean, min, max, ice season
```

### Sea ice

The sea of each cell keeps an enthalpy rather than a temperature (Wagner & Eisenman, 2015): above zero it is open water warmer than its freezing point (`climate.sea_freezing_c`), below zero it is sea ice, whose thickness is the latent heat it would take to melt it. Ice therefore grows through the winter and must melt in spring before the water can warm, so it lags the seasons and damps them. It also insulates the water below (`climate.sea_ice_conductivity_wmk`): the surface of thick ice gets much colder than the sea under it, so winters over the ice are harsh. Thin ice is broken by leads of open water and insulates less (`climate.thin_ice_m`), so the surface temperature joins the water's smoothly as the ice melts out. The ice brightens the sea as it thickens (`climate.sea_ice_albedo_thickness_m`). It stops growing at `climate.sea_ice_max_m`: past that, the deep ocean supplies the heat its base loses (`deep_ocean_wm2()`, part of the energy budget), instead of the centuries it would take to thicken further. With Earth's orbit and an Earth-like sea, polar sea ice is about a metre thick in winter and mostly melts in summer, and the global mean is about 13–14 °C. `sea_ice_thickness(t, column)` and `ice(t, column)` (sea ice, snow and ice sheets) read it per column. Landmasses that stand high above the sea are cold, snowy plateaus: the planet's hypsometry matters as much as its orbit.

### Ice ages

`Glaciation` grows ice sheets on land over thousands of years. The orbit and spin drift in slow cycles (`cycles.*`, from the star system's own values): the spin axis precesses (`cycles.precession_kyr`), so the season of the closest approach to the star moves; the obliquity nods (`cycles.obliquity_amplitude_deg`, `cycles.obliquity_kyr`); the eccentricity breathes (`cycles.eccentricity_amplitude`, `cycles.eccentricity_kyr`); `orbital_state(params, cycles, years)` gives the star system at any time. Every glacial step (`glacial.step_years`) solves the climate for the orbit and the ice of that time, starting from the previous climate and under the previous step's clouds, and takes the mass balance of each cell's land from its year: snowfall where the surface is below `precip.snow_temperature_c`, the precipitation of that climate (below; or, with `glacial.snowfall_from_precipitation = false`, a formula that gives less snow in colder air: `glacial.snowfall_m_per_year`, `glacial.snowfall_per_k`), and melt per degree-day above it (`precip.melt_mm_per_degree_day`, in mm of water, the same as the snowpack of the rivers). The surface is at the height of the rock plus the ice, so a thick sheet cools itself: ice begets ice. The ice flows to its neighbours, downhill along its own surface (`glacial.ice_flow_per_kyr`), calves into the sea, and whitens and raises the land in the next climate. `sea_level_change_m()` is the drop of the sea the ice sheets cause. It is not applied to `planet()`, on which the climate is solved: take it with a lower sea (`VoxelPlanet::with_sea_level`) to run the rivers out to the coast of the ice age, as the viewer does, and `history()` keeps one record per step: orbit, temperature, ice sheets, sea ice and sea level. `star()` is the star system at `years()`, and `climate()` its climate with its precipitation, always both: with the snowfall formula the precipitation is solved once at the end of `advance()` and does not feed the climate.

```cpp
#include <sphorex/surface.hpp>
using namespace sphorex::surface;

auto shared_planet = std::make_shared<const VoxelPlanet>(planet);
Glaciation ice_age(shared_planet, star, ClimateParams{}, GlacialParams{});
ice_age.advance(40'000.0);                           // 40 glacial steps of 1000 years
double sea = ice_age.sea_level_change_m();           // e.g. -15 m
const SurfaceClimate& then = ice_age.climate();      // the climate after them, with its precipitation
```

### Precipitation

The energy balance has temperatures but no winds; `Precipitation` diagnoses them, carries water vapour along them, condenses it into clouds that drift with the wind and rains them out, through the year, on the climate's mesh. At every snapshot the thermal equator is where the zonal mean temperature peaks, times `precip.belt_shift`: it follows the seasons, but less than the heat does, so the subtropics stay under the dry highs most of the year and have deserts (at 1 the rain reaches them every summer). Pressure belts sit around it: the intertropical low on it, the subtropical highs `precip.hadley_edge_deg` poleward (wider on slowly turning planets), the subpolar lows near 60° and the polar highs. Land warmer than its latitude's mean adds a thermal low, and colder land a high (`precip.thermal_pressure_per_k`), which gives monsoons and winter highs. Air flows down the pressure gradient, turned by the spin (`precip.max_deflection_deg`, `precip.wind_speed_ms`), so trade winds, westerlies and polar easterlies emerge. Higher up the wind turns westerly where it gets colder towards the pole (the thermal wind: `wind_shear_sample()`, from the zonal mean temperatures, times `precip.thermal_wind`), which gives the mid-latitudes jets, some 20–35 m/s at 10 km and strongest in winter; `wind_aloft_sample()` is the wind at any height, from `precip.cloud_wind_scale` times the surface wind just above the ground. Each cell holds a column of vapour and one of cloud water:
* the vapour gets evaporation from open sea towards saturation at the sea's temperature (Clausius–Clapeyron: `precip.vapor_at_0c_mm`, `precip.vapor_per_k`, `precip.evaporation_days`). Sea ice stops it. Land evaporates through a soil bucket (`precip.soil_capacity_mm`) that rain fills, so dry land stays dry;
* above `precip.condensation_humidity` of saturation at the air's temperature it condenses into clouds within hours, and so does rising air: air rises where winds converge (`precip.boundary_layer_km`) and where they blow up a slope, and it cools by `climate.lapse_rate_k_per_km`, so it loses its vapour over a height of 1 / (`precip.vapor_per_k` × lapse rate), about 2.2 km;
* the clouds ride a faster wind than the vapour (the one 3 km up, `Precipitation::kCloudLevelKm`), so they drift away from where they formed: off the sea onto the coasts and up the windward slopes. Both are mixed by eddies (`precip.mixing_m2_per_s`, at most 10⁷). In dry air the clouds evaporate back (`precip.cloud_dissipation_hours`) and sinking air dissolves them;
* cloud water above `precip.autoconversion_mm` rains out in `precip.precipitation_hours`: only thick clouds rain. The cloud water sets the cloud cover, 1 − exp(−water / s), where s is `precip.cloud_cover_mm` at 15 °C and shrinks with the square root of the air's saturated vapour: in cold air thin ice clouds cover as much sky with less water, so polar skies stay cloudy.

The result: cloudy, wet tropics under the thermal equator, clear skies and deserts under the subtropical highs, in continental interiors and in the lee of mountains, and cloudier, wetter mid-latitude storm tracks. With the default star it amounts to about 1 m of water per year, less over land than over sea, under about 46 % of the sky clouded. Below 0 °C the precipitation falls as snow, and that snow feeds the ice sheets of `Glaciation`. `ClimateMap::column_field()` interpolates any per-cell field, such as the annual precipitation, to the planet's columns. The latent heat of the rain does not feed back on the temperatures; the clouds do.

### Clouds in the climate

Clouds shade the surface and hold its infrared back. `ClimateMap` takes a cloud cover per cell and snapshot (`ClimateInputs::cloud_cover`): the starlight a cell absorbs is multiplied by (1 − a·c) / (1 − a·c₀), with `climate.cloud_albedo` a, and the infrared it emits is lowered by G·(c − c₀), with `climate.cloud_greenhouse_wm2` G. The albedos and `climate.olr_a_wm2` were calibrated with the average clouds already in them, so the effects are counted from a reference cover c₀ (`ClimateParams::cloud_reference_cover`): a planet with that cover everywhere has the same climate as one without a cover. A full deck cools (the shade beats the greenhouse, as on Earth), a clear sky warms, and clouds damp the seasons over land. `solve_cloudy_climate()` solves them together: the climate, its clouds, then the climate again under those clouds (`precip.feedback_passes` times; 0 = the clouds do not change the temperatures). Going on from a previous solution starts under its clouds and needs no extra pass, which is what each glacial step and each move of the sea in the viewer do. With the defaults the cloudy thermal equator is nearly a kelvin cooler, the clearer mid-latitudes a little warmer, the seasons of high-latitude land about 2 K milder, and the global mean hardly changes, at 13–14 °C. A colder planet has less vapour and fewer clouds, so more sunlight: the clouds damp ice ages a little. `cloud_shade_wm2()` and `cloud_greenhouse_wm2()` give their global effect against the reference cover.

```cpp
#include <sphorex/clouds.hpp>
using namespace sphorex::clouds;

SurfaceClimate world = solve_cloudy_climate(planet, star, ClimateParams{}, PrecipitationParams{});
const ClimateMap& climate = world.map();              // under its own clouds
const Precipitation& rain = world.precipitation();    // the water cycle of that climate
```

```cpp
Precipitation rain(climate, star, PrecipitationParams{});
double p = rain.annual_precipitation_m(i);           // m of water per year in mesh cell i
double now = rain.precipitation().at(t_days, i);     // mm per day at time t
double sky = rain.cloud_cover().at(t_days, i);       // share of the sky under clouds
std::vector<double> all = rain.vapor().field(t_days); // of every cell (YearlyField)
Vec3 wind = rain.wind().sample(k, i);                // m/s, at sample k of the year
```

### Clouds

The model's cells are hundreds of kilometres across; `CloudField` draws the clouds inside them, at any direction and time, from the planet's seed. Seeded fractal noise (`clouds.scale_km`, `clouds.octaves`) is cut at the threshold that leaves exactly the model's cover above it, with soft edges (`clouds.softness`), so the clouds hide the share of the sky the model says. The model's cover, water, humidity and wind are averaged at the vertices of the climate mesh and interpolated linearly within its cells, so the clouds have no seams between them. The pattern drifts with the wind at the middle of the clouds' height, so tall clouds outrun low ones; every `clouds.lifetime_hours` a new one forms while the old one dissolves (two patterns half a lifetime apart are blended), so the clouds change without jumping. Each pattern is laid out at the middle of its life: a point shows the noise, and has the model's cover, water and humidity, of the place its air is at then, found by following the wind from the vertices of a mesh of about 200 km cells (`Frame::origin`). Whole cloud masses therefore travel at the wind's speed, about 900 km a day on average (some 600 in the tropics and 1000–1300, eastwards, in the mid-latitudes with the Earth's orbit), and still lie on average where the model has them. The model only has the season's mean winds, so the travelling lows of the mid-latitudes are added here: up to `clouds.storms` in each hemisphere, born where the westerly shear is strongest, carried by the wind at 4 km for `clouds.storm_days` while they grow and fade (`storms(t_days, weather_days)`). Their winds (`clouds.storm_wind_ms` at `clouds.storm_radius_km`) wind the clouds into spirals, anticlockwise in the north, with more clouds ahead of them and clearer skies behind. They also change the weather of the moment (`weather(t_days, weather_days)`; `Weather::at(probe)` reads it at a point): it rains harder under their clouds and less around and behind them, so that the planet's total stays the model's at every moment, and their winds bring warm air ahead of them and cold air behind, from as far as `clouds.storm_air_hours` of wind along the zonal mean temperature (up to some 12 K, zero on average). The climate does not see any of this: its mean rain already has the storm tracks, and the rivers, the snow and the ice follow it. Over a year the storms change the rain of a place by 5–10 % and its temperature by half a kelvin at most. The same seed gives the same clouds at the same time. What follows from the air of a point alone (its base, depth, top, genus and rain) is `CloudGenera`'s, which keeps no state (`clouds.genera()`, or built from the `CloudParams` and a climate). Their heights come from the moisture model. The base is the lifting condensation level of the air (`cloud_base_km(sample)`): rising air meets its dew point about 125 m up for every kelvin between them, and with the model's saturated vapour that gap is −ln(RH)/`precip.vapor_per_k` for its relative humidity RH, so damp air gives low clouds and dry air high ones; all lie `clouds.lowest_base_km` higher than that. It is measured over the mean height of the land and sea around (`ground_km(probe)`, smooth over hundreds of kilometres) and not over each slope, so the clouds are level across a mountain range, and its peaks reach into the low ones or stand above them. The depth holds the cloud's water (`cloud_depth_km(sample)`): the model's cloud water gathered under the share of the sky the clouds cover, at `clouds.water_content_g_m3`, so the wet clouds that rain tower over thin ones, and within a cloud it grows from its edges to its cores (`Sample::thickness`), which gives overcast skies a relief that drifts too, and so has its base (`local_base_km(sample)`): the systems' cores, with the most water, lie up to half `clouds.base_relief_km` lower than the condensation level and their edges as much higher, and each single cloud (below) up to `clouds.base_relief_km` higher or lower than that; none rises above `clouds.tropopause_km` over the sea. With the defaults the bases lie mostly 1.5–5 km above the sea and the tops 2–12 km. Each cloud is one of the ten genera (`genus(sample)`, `CloudGenus`), from its height, its depth, the share of the sky its air covers (`Sample::cell_cover`), its rain and how unstable its air is (`instability(sample)`). The model's air temperature at the ground and its ascent ride with the clouds (`Sample::temperature_c`, `Sample::ascent_ms`): warm air, rising air and the cold air behind a storm are unstable and make heaps, cumulus, and cumulonimbus where they are deep and rain hard; cool air, sinking air and the warm air ahead of a storm are stable and make layers, stratus where they cover the sky and their base is low, stratocumulus, and nimbostratus where they are deep and rain. Bases over `kMiddleBaseKm` (2.5 km over the ground around) give altostratus where they cover most of the sky and altocumulus where they are broken; bases over `kHighBaseKm` (4.5 km), and thin clouds colder than −25 °C, are of ice: cirrostratus, cirrocumulus in unstable air, cirrus. So the tropics fill with cumulus and cumulonimbus, the subtropical highs and the cold seas with stratocumulus and stratus, the storm tracks with nimbostratus, and the polar air with stratus and thin cirrus. Over all of them a second, thin layer of ice clouds may lie, with a finer pattern of its own (`Sample::high_cover`, `high_thickness`), drifting with the clouds under it. It covers its own share of the sky (`high_cell_cover(sample)`, in `Sample::high_cell_cover`): sheets of ice ahead of the storms, in the warm air they bring (the warm fronts' cirrus and cirrostratus, up to 85 % of the sky from 4 K of warm air); the anvils that spread from the tops of the storms of warm, unstable, rainy air (`anvil(sample)`, up to 80 %); and some thin cirrus, up to 25 %, wherever the air is damp. Its base is where the air is colder than −25 °C (`high_base_km(sample)`, over the ground around, at least `kHighBaseKm`): some 8 km above the sea in the tropics and 5–7 km near the poles. It is `clouds.high_depth_km` deep at its mean (0 = no high clouds), up to 2.5 times that in the anvils, and lies over the other cloud of its column and under the tropopause. Its genus (`high_genus(sample)`) is cirrostratus where it covers most of the sky, cirrocumulus in unstable air away from the anvils, and cirrus otherwise. With the defaults it covers about a quarter of the planet, half of it over other clouds, mostly cirrus, with the cirrostratus of the anvils in the tropics and of the warm fronts in the mid-latitudes. The genera feed back on the climate. Each shades the surface and holds its infrared back in its own way (`radiation(genus)`, against the climate's mean deck of `cloud_albedo` and `cloud_greenhouse_wm2`): the low layers, whose tops are nearly as warm as the ground, send much starlight back and hold little infrared (stratus 1.05 mean decks of shade and 0.2 of greenhouse, stratocumulus 1.0 and 0.3); thin, cold ice lets the starlight through and holds much infrared (cirrus 0.25 and 1.2); towers do both (cumulonimbus 1.5 and 1.55). `CloudGenera::radiative_cover(climate)` takes the genera of the mean air of each climate cell and snapshot (`mean_sample(climate, k, cell)`, no storms), its cloud and the high clouds over it, and gives the climate (`ClimateInputs::cloud_shade`, `cloud_greenhouse`) as many mean decks of shade and of greenhouse as they make, blended with its plain cover by `clouds.genus_feedback` (0 = the cover alone). `solve_cloudy_climate` does so on every pass, without drawing any clouds, so `clouds.lowest_base_km`, `water_content_g_m3`, `cloud_km`, `high_depth_km` and `genus_feedback` change the climate, and the other cloud parameters only their looks. The table is scaled so that on Earth-like planets the global mean temperature moves by under a kelvin, while the cells under stratocumulus and stratus cool by up to 2 K and those under cirrus warm by as much. The systems of the cover pattern break into single clouds about `clouds.cloud_km` across (300 km; 0 keeps the systems whole), cut from a smooth pattern of their own (two octaves) at the threshold that keeps the cover the systems leave to their genus: heaps and ripples always leave gaps between them, even where they fill the sky (`small_share(genus)`: from 35 % of it for cirrus to 70 % for cumulonimbus), while the sheets (`is_sheet(genus)`: stratus, nimbostratus, altostratus, cirrostratus) only open in a few gaps where they are thinning. Each rises from its edge to its core, a dome (`Sample::puff`, `dome(thickness, puff)`), and each has its own base (`Sample::base_shift`): up to `clouds.base_relief_km` higher or lower than its neighbours' and about level across it, so that the bases of the low clouds are not one ceiling. Their water sets their genus, but the depth of their body (`body_depth_km(sample)`) is bent towards the typical depth of that genus (`typical_depth_km(genus)`: 0.5 km for stratus, 0.8 for stratocumulus and altocumulus, 1.5 for cumulus, 2 for altostratus, 3.5 for nimbostratus, 10 for cumulonimbus) as the square root of their ratio (four times the water, twice the depth), so the layers are thin and only the storms tower. A tower stops where its air is no warmer than the air around (`top_limit_km(sample)`): the deepest, at the cores of their single clouds, at `clouds.tropopause_km`, and the thinnest up to 35 % (`kTopSpread`) lower; within 1.5 km of that limit (`kTopSoftKm`) their tops bend over towards it without reaching it (`top_km(sample, base_km)`), so the storms do not all end at one flat ceiling.

The model's rain is a smooth mean over its cells, dry sky included. `local_rain_mm_day(sample)` gathers it in the cores of the clouds, where it grows with the square of their thickness, so that it rains in showers while the mean stays close to the model's. Rain is shown falling where there is at least `clouds.rain_from_mm_day` of it. This is only how the rain looks: the climate, the rivers and the ice follow the model's.

```cpp
CloudField clouds(world, CloudParams{}, seed);       // of a SurfaceClimate
CloudField::Probe at = clouds.probe(direction);      // precompute for points sampled often
CloudField::Frame now = clouds.frame(t_days);        // the model's state at time t
double cover = clouds.sample(at, now).cover;         // 0 = clear .. 1 = overcast
```

### Rivers

`Rivers` runs the rain and the mountains' snow down to the sea on the planet's own columns, much finer than the climate mesh. Each land column gets the precipitation and surface temperature of each season (the lapse rate makes mountains colder): below `precip.snow_temperature_c` the precipitation piles up as a snowpack that melts at `precip.melt_mm_per_degree_day` (`SnowParams`, by default those of the climate's precipitation; the melt changes the rivers and the ice sheets, not the climate), so mountain rivers swell in spring and summer; snow that never melts feeds them as glaciers would. Part of the water evaporates, by Fu's Budyko curve with a potential evaporation that grows with the temperature (`rivers.pet_mm_per_day_per_k`, `rivers.budyko_omega`); of the rest, `rivers.baseflow_share` seeps through the ground and flows all year. A priority flood from the sea gives every column a way down, over the lowest rim of any depression. Depressions deeper than `rivers.lake_min_depth_m` are lakes, which evaporate `rivers.lake_evaporation_scale` times the potential: a lake that loses more than it gets does not spill, and covers only the lowest part of its closed basin; the rest is a dry lake bed. Columns that carry a minimum discharge from a basin wide enough are rivers, with a Strahler order. The minimum discharge follows the area of a column, which halves with each depth `n`: `rivers.river_min_discharge_m3s` at `n` = 12, doubled for each level coarser and halved for each level finer (`rivers.min_discharge_m3s()`), so coarse grids show only the great rivers and fine ones add their tributaries. The width tells valleys from smooth slopes, where the water runs down in parallel strips that would turn the whole slope into rivers: a river starts where its basin's columns, over the length of its longest course, reach `rivers.river_min_basin_width` (about 1 in a strip, several where tributaries meet; `rivers.basin_width(c)`), and goes on downstream from there. With the defaults about four fifths of the land drains to the sea, which gets about a million m³/s.

```cpp
Rivers rivers(shared_planet, world, RiverParams{});  // under its SurfaceClimate
double q = rivers.discharge_m3s(c);                  // annual mean leaving column c
double spring = rivers.discharge_at(t_days, c);      // at time t
std::uint32_t down = rivers.receiver(c);             // column the water flows to
WaterKind what = rivers.kind(c);                     // sea, land, river, lake or dry lake bed
```

### Biomes

`Biomes` gives each land column one biome from its climate over the year, in the manner of Whittaker's diagram. Ground that never thaws, or under an ice sheet, is ice; where the warmest time of the year stays under 10 °C no tree grows and it is tundra. The rest is cold, temperate or warm by its mean temperature (borders at 4 and 18 °C), and dry or wet by its moisture: the precipitation over the potential evaporation, which grows with the temperature as that of the rivers does (`rivers.pet_mm_per_day_per_k`, so it changes both), so the rain that keeps a forest in a cool land leaves a hot one dry. The temperatures are those of the surface, so mountains have belts of biomes as they rise. Rates are per day, so the biomes mean the same with years of any length; the seasons of the rain do not count.

| | dry | between | wet |
|---|---|---|---|
| warm | desert | savanna | tropical forest |
| temperate | cold desert | grassland | temperate forest |
| cold | cold steppe | taiga | taiga |

```cpp
Biomes biomes(*shared_planet, world);          // under its SurfaceClimate, with the rivers' evaporation
Biome b = biomes.kind(c);                      // of column c (Biome::Sea under the sea)
double moisture = biomes.climate(c).moisture();
BiomeWeights share = biomes.weights(c);        // blended across the borders, to draw them
```

### The whole planet

`build_planet_models()` runs every model of a `PlanetConfig` in order (terrain, star, moon, climate and precipitation, clouds, rivers, biomes) and returns them as a `PlanetModels`. With a number of years it runs an ice age first (`Glaciation`): the climate and the star are those at its end, and the sea of `planet` is lowered by the water of the ice sheets, so the rivers reach the coast of the ice age; `climate_planet` keeps the sea of the configuration, on which the climate is solved. Every model is a `shared_ptr` to a model that never changes, the moon null when there is none. Given the planet built before, it takes from it whatever does not depend on what changed: the terrain stays when only the sea moves (and the climate goes on from the previous one), the climate when only `clouds.*` or `rivers.*` change, a longer ice age goes on from the previous one, and the star and the moon stay when nothing of theirs changed. A model kept is the same object as before, so comparing the pointers tells what was built again. What it keeps follows from `changed()`, so a new parameter only needs its `Affects`; `same_terrain()` and `same_climate()` tell what a change of configuration keeps. Of `clouds.*`, those that make the clouds' genera (`lowest_base_km`, `water_content_g_m3`, `cloud_km`, `high_depth_km`, `genus_feedback`) shade and warm the climate, so they solve it again; a test checks that the others leave it as it is, bit by bit. Given a `ProgressSpan` of a `Progress` (`sphorex/progress.hpp`), it reports how far it has gone, each model a share as `planet_models_cost()` weighs them, and names the model under way; another thread can read it, or cancel it, and the build then throws `Cancelled` before the next model (or the next glacial step of an ice age). The viewer builds its planet with it.

```cpp
PlanetConfig config;
config.sea = SeaLevel::ocean_fraction(0.7);
PlanetModels planet = build_planet_models(config);
config.rivers.budyko_omega = 3.0;
planet = build_planet_models(config, 0.0, &planet);         // only the rivers run again
PlanetModels later = build_planet_models(config, 5000.0, &planet);  // after 5000 years of ice age
```

### Threads

The climate (`ClimateMap`) and the water cycle (`Precipitation`) step their mesh cells on several threads (`std::thread`; every library but `sphorex_star` links `Threads::Threads`). On them too, `SurfaceMesh` works out its cells and their neighbours, `TectonicPlanet` measures its plates, `VoxelPlanet` samples the terrain and sorts its elevations, `Rivers` works out the water of each column, and `CloudField` the winds and the storms of a moment. The cells are split into fixed blocks of 256, so the results are the same with any number of threads; a mesh of fewer than two blocks runs on one. They use as many threads as the hardware has, or `SPHOREX_THREADS` when that environment variable is set to a positive number (`SPHOREX_THREADS=1` runs on the calling thread alone). The loops of the climate and of the water cycle also take several cells at once, and those of the noise several points (`GradientNoise` over a span of them, or over the octaves of one: `octaves`, `octaves3`, `fbm`, `fbm3`), up to four with AVX2 when built with GCC for x86-64 Linux, which is chosen as the program starts; the results do not depend on it.

## Viewer

`viewer/` contains `sphorex_viewer`, an optional window onto a deep planet: a planet of cells of a metre, generated as the eye needs it, to fly over, walk on and dig. It uses [raylib](https://www.raylib.com/) and links against the core and `sphorex::procgen`; none of the libraries depends on raylib.

<p align="center"><img src="images/deep-surface.png" alt="The deep planet from the ground: a temperate forest under nimbostratus and rain" width="70%"></p>

It is off by default. Enable it with `SPHOREX_BUILD_VIEWER`:

```bash
cmake -S . -B build-viewer -DCMAKE_BUILD_TYPE=Release -DSPHOREX_BUILD_VIEWER=ON
cmake --build build-viewer
./build-viewer/viewer/sphorex_viewer
```

If raylib 5.5 is not installed, CMake downloads it from its GitHub repository (tag `SPHOREX_RAYLIB_TAG`, default `5.5`). To forbid the download, pass `-DSPHOREX_FETCH_RAYLIB=OFF` and point `CMAKE_PREFIX_PATH` at an installed raylib.

System requirements for building raylib:

- **Linux (Debian/Ubuntu):** `sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev`.
- **Windows:** no extra packages; build with Visual Studio or MinGW.

### Command line

The planet it is made on: `--seed n`, `--plates n`, `--continental f`, `--ocean f` or `--sea-level km`, `--equalization e`, `--elev-min km` and `--elev-max km` (a fixed elevation range instead of fitting it to the terrain), and any parameter by name (see [Parameter files](#parameter-files)).

The deep planet: `--deep-edits dir`, `--deep-pixels px`, `--deep-height m`, `--deep-rivers m3/s|off`, `--deep-cache dir|off` and `--deep-orbit` (see [The deep planet](#the-deep-planet)). The eye: `--stand lat lon` (it starts over the land nearest to that latitude and longitude, in degrees, north and east positive; without it, over dry land drawn at random each time), `--look heading pitch` (where it looks at the start, in degrees: the heading from the north towards the east and the pitch over the horizontal), `--zoom x` (the binoculars start x times magnified) and `--time days`. What is shown: `--no-clouds` hides the clouds, `--no-rain` the rain and snow under them, and `--no-ui` the text and the panels.

Runs that end by themselves: `--screenshot file.png` waits for every chunk in view, with the time stopped, saves the image in the working directory and exits. `--benchmark n` times `n` frames without moving, as fast as they can be drawn, prints their times and exits. `--deep-turns n` waits for all the chunks picked, then turns a quarter to the right `n` times, each once all is in again, and prints how long each took and in how many frames.

A bad number, an option without its values or a file that cannot be read stops the viewer with a message that names the option (`--plates: bad number 'many'`); an unknown argument is only reported.

**GPU.** On a computer with two GPUs the viewer draws on the faster one, the discrete GPU, and prints the one it got (`GPU: ...`) when it starts. On Windows it asks the NVIDIA and AMD drivers for it; on macOS GLFW already does. On Linux it reads the GPUs from sysfs (`viewer/src/gpu_choice.*`) and, when the best one is not the default, names it to the drivers (`DRI_PRIME`, plus the PRIME offload variables for NVIDIA's own driver). To choose another, set `DRI_PRIME` yourself, as `DRI_PRIME=pci-0000_00_02_0`.

### Parameter files

Any parameter, the planet's and the deep planet's (`deep.*`), can be set by name with `--set name=value` (repeatable) or loaded from a file with `--params file`; the options after them override them. `--print-params` writes every parameter with its current value and exits; its output is a valid parameter file (`examples/deep.params` is what it writes with the defaults, kept so by a test). Files saved by older versions still load: parameters that were merged or removed are converted or ignored (see `parameters.hpp`), and so are those of the former surface camera (`viewer.*`). The panel's `Save` button writes them all to `planet.params`. The libraries read the same file and skip the `deep.*`.

```bash
./build-viewer/viewer/sphorex_viewer --print-params > my.params   # edit it, then:
./build-viewer/viewer/sphorex_viewer --params my.params --set seed=7
```

### The deep planet

The viewer opens a planet of cells of a metre: a `DeepBall` of depth 45 over the Earth's radius with 20 km of air, its `DeepTerrain` from a procedural planet of the planet options (`--seed`, `--plates`, `--ocean`, `--sea-level`, its grid `grid.*`…), whose sea, climate, biomes and rivers it takes (`deep_terrain_params`, `DeepClimate`, `BiomeSurface`, `deep_waters` with the rivers of `--deep-rivers m³/s` or more, 100 by default, `off` for none; the planet's models are built at the start, 0.8 s with the defaults, and its rivers laid in 4 s more the first time, then read from the cache folder of `--deep-cache dir`, `$XDG_CACHE_HOME/sphorex` or `~/.cache/sphorex` by default, `off` for none), its `DeepEdits` and a `ChunkStore` that meshes (`viewer/src/deep_world.*`, `deep_renderer.*`, `deep_app.*`). The eye starts walking, 1.7 m over the land nearest to `--stand lat lon` or, without it, over a place of dry land (no sea, river or lake) drawn at random each time — at 20° N 10° E and flying for `--screenshot`, `--benchmark` and `--deep-turns`, so that they are alike from one run to the next —, looking as `--look heading pitch` says; `--deep-height m` starts it higher, and `--deep-orbit` in orbit over it (`O`, below). `--deep-pixels px` sets how large the cells look at most (6 by default; 3 for twice the triangles, 12 for half), and `--deep-edits dir` keeps the edits in a folder, to find them there the next time (without it, they are lost on leaving).

All of these, and those of the deep planet that are not the planet's, are parameters `deep.*` of the parameter file (`viewer/src/deep_params.hpp`): `deep.pixels`, `deep.height_m`, `deep.rivers_m3s` (`off` for none), `deep.cache`, `deep.edits`, `deep.max_fps` (frames a second at most, 60 by default, so that the GPU does not work and warm for frames the eye does not need; 0 for as many as the screen shows; `--benchmark` and `--deep-turns` take all they can: it is taken to a whole number of the screen's refreshes a frame, the nearest, so that the frames are about as long and the view moves evenly, which on a screen of 144 Hz makes 60 into 72, one in two, `frame_pace.hpp`); the ball's `deep.depth` (40 to 52) and `deep.sky_m`; `deep.cloud_pixels`, how large the clouds' cells look at most (20 by default); the terrain's detail, `deep.terrain.*` (`tectonic_spacing_km`, `detail_wavelength_m`, `detail_amplitude_m`, `detail_gain`), its mountains, `deep.mountains.*` (`uplift_km`, `amplitude`, `gain`, `ridges`, `fine_wavelength_m`, `fine_gain` of `DeepMountainParams`), and its caves, `deep.caves.*` (those of `DeepCaveParams`; `deep.caves.depth_m = 0` for none). The rivers and lakes laid with `deep.rivers_m3s` take `deep.rivers.*` (`width_coefficient`, `depth_coefficient`, `step_m` of `DeepRiverParams`, and `lakes`, `true` or `false`) and the shapes of their banks, valleys and meanders, `deep.waters.*` (those of `DeepWaterParams`; meanders that would fold the ground over itself are refused when the planet is made). How its water and air are drawn is `deep.view.*` (`DeepView`): `water_sigma`, the light the water takes per metre (0.06); `air_m`, how far along the sea the haze takes all but 1/e of the light (30 km), and `air_scale_m`, the height over which it thins out by e (3 km); `sky_scale_m`, that over which the sky's blue thins out (25 km); and on the surface the blur of what is far, `blur_px`, the most of it (3 pixels, the deviation of a gaussian; 0 for none), and `blur_m`, the distance at which it is 1 − 1/e of that (10 km), farther through the binoculars by their zoom. These change only the picture, not the terrain. The heaps' numbers are `deep.heaps.*` (see the clouds, below). The sea, the plates and the range of the relief still come from the planet. `--print-params` writes them with the planet's, and `--params` and `--set` read them (see [Parameter files](#parameter-files)). A ball of another depth or a terrain of other detail, mountains or caves is another terrain: the edits of `--deep-edits` are refused for it, and its rivers are laid again (the cache knows them apart), as they are for rivers or waters of other parameters.

Each frame the chunks are picked again (`ChunkSelection`, in a view 35% wider than the window, with the edits' classifier) when the eye has moved by a twentieth of its height over the ground or turned out of that margin, and asked of the store nearest first. In the viewer they are picked on a thread of their own (`DeepWorldOptions::pick_in_background`), so the frames go on meanwhile; only the first picks are waited for. With them a backdrop is picked all around the eye, not only in the view, its cells looking at most 32 times larger, and asked of the store after the view: some hundreds of coarse chunks. Of the view, those in the window are asked for first, nearest first, then those only in its margin, then (from over the ground) those wholly under it, which only the caves' entrances show (`DeepWorld::in_window()`, `seen()`). A chunk picked whose mesh is not ready yet is drawn as before: the coarser chunk drawn there, or the finer ones, or the coarser chunk of the backdrop; so on turning the view is at once there, coarse, and sharpens as its chunks come. The meshes are sent to the GPU as they come, up to 160 a frame, those picked first, then the backdrop; those neither picked, drawn nor of the backdrop are kept while they fit in 384 MiB, for turning back, the least recently wanted dropped first. Of the chunks drawn, only those within the window's side planes go to the GPU each frame (those of the margin wait there, for turning). Each chunk is drawn from its origin less the eye, taken in doubles, so the floats on the GPU are never more than some kilometres from the eye: the world is not moved nor the view, the eye stays at the origin. The depth is the logarithm of the distance, a part in a million from 5 cm to 100 000 km.

The ground is drawn first, then the water over it from both sides, blended, reading the depths of the ground: its colour lets through what is behind it as water does, `1 − exp(−σ·d)` over the way `d` through it (σ = 0.06 per metre by default, `deep.view.water_sigma`: the bottom is gone some 50 m down), so shallow water shows the sand and deep water is dark blue, with the sky reflected at grazing angles. Under the water, everything fades into its colour by the way to it, with the same σ. Each face has the colour of its material, with a grain fixed to the world; the sides of a layer of plants show the soil under them. A second line over the view gives the climate of the ground under the eye: its biome and the material under the feet (up to 20 m down), its height, mean and summer temperatures, rain and ice sheet (`DeepClimate::climate_at`), or how deep the sea is.

**Moon.** The deep planet has the moon of its planet (`star::Moon`, `deep_background.frag`), where it is in the sky at the time, as large as it is from the eye, with its true phase. It is lit by the sun: its dust, its markings turning with it, the planet's shine on its night side, and the planet's shadow, which leaves it red in an eclipse. The air's sky is over it, so by day it is pale. It hides the stars and the sun behind it, the clouds hide it, and under the horizon there is none. In an eclipse of the sun, the light of the sun on the ground drops by the share of its disc that the moon hides from the eye (`Moon::starlight_at`). On the Earth it is half a degree across, some 9 pixels in a window 860 high.

**Weather.** The deep planet has the date and the star of its planet: the time starts at 10:00 local time under the eye on the day of `--time` (day 0 without it; with it, at that very time), and goes on as the clock's, except in `--screenshot`, `--benchmark` and `--deep-turns`, where it stands still; `T` and `Y` move it an hour a second. The sun is the star's (`StarSystem::star_direction`), so the days and nights, the seasons and the latitudes are those of the planet. Over it are its clouds, as blocks, and its rain and snow (`deep_weather.*`, `deep_clouds.*`; `--no-clouds` for none, `--no-rain` for clouds without them), from the clouds of its climate (`CloudField`):
* A `WeatherMap` samples the `CloudField` at one time on a grid of 101 × 101 points 4 km apart on the plane that touches the planet under the eye (400 km across): the air of each place, as in one of its single clouds. That is its clouds' genus, the share of the sky they cover (that of their systems, `Sample::cell_cover`, of which the single clouds of the heaps and ripples leave the rest clear, `CloudGenera::small_share`), their base (the lifting condensation level of the air), the top of their deepest (for the heaps, that of the strongest thermals), their rain, their wind, whether what falls is snow, and the high ice clouds over them. The single clouds are drawn by `CloudShape`, not taken from the `CloudField`. Over land the heaps follow the day (`Daylight`, from the star and the ground of the deep planet). The ground warms the air as the star is high over it, and the air keeps that warmth for some 2 hours. Over land the heaps cover as much more of the sky than their mean of a day as that warmth is over its mean (up to `small_share`), and they rise as high as its root over 1.5 says (all the way from there on). The sea warms the air as much by night as by day. So over land the sky clears at night, a few shallow cumulus come out in the morning, and they cover most of the sky and tower in the afternoon. Between its points the map is interpolated, the heights weighted by the cover. It is made again once the eye is 50 km from its centre or its time 10 minutes from the clock's; past it the sky is clear.
* The heaps (cumulus, cumulonimbus) are clouds of rising air (`HeapField`, `deep_heaps.*`):
  * **Thermals.** Each is a thermal that rose from the ground to the condensation level, so each has a flat base. That base is up to 50 m higher or lower than its neighbours', as its air is a little drier or damper.
  * **Shape.** Over its base it goes on rising in bubbles: a stack of half-ellipsoids, the higher narrower and the stack a little tilted. Ten smaller ones bulge from the upper side of each, and six smaller still from each of those: the cauliflower of a cumulus. Many thermals stop low and few rise to the map's top: a heap's depth is (0.25 + 0.75 u²) of it, u uniform. Each heap is 1.2 times as wide as it is deep, give or take a quarter.
  * **Where.** The thermals rise at points scattered over the planet from its seed, one per cell of a grid in space that touches the sea level, jittered in it, so they are as many on every square metre. The grids come in spacings half an octave apart from 300 m; those of a place are about half as wide as its clouds are deep. Each thermal rises if a draw of its own is under the chance that makes its heaps cover the map's share of the sky; their mean footprint over their lives is measured once from 256 heaps.
  * **Life.** A heap lives 40–95 % of an hour. It grows from a small one to its full height and width in the first 40 % of its life, and its bubbles shrink and part in the last quarter. Three sets of grids rise in epochs of an hour, a third of one apart, each heap at a time of its own, so some are always being born, growing and dying. Each drifts with the map's wind from where it was at the middle of its epoch. All these numbers are those of `HeapParams` (`deep_heaps.hpp`), `deep.heaps.*` in a parameter file: the epochs (`epoch_hours`, `sets`, `shortest_life`, `longest_life`), the grids (`finest_spacing_m`, `grids`, `spacing_per_depth`, `spacing_per_cell`, `most_cover`), the shape of a heap (`radius_per_depth`, `most_stacked`, `lean_most`, `children`, `grandchildren`), its life (`growing`, `dissolving`), its base (`base_spread_m`), its rain (`rain_depth`, `raining_m`, `rain_width`) and the depth of a cumulonimbus (`tower_m`). Those that only make sense together (a shortest life over the longest, growing past dissolving) are refused once all the options are read.
  * **Rain.** Those at least 2 km deep and half as deep as the deepest rain under their middle, in their prime, where the place's clouds rain at least `clouds.rain_from_mm_day`.
  * **From far.** Seen in cells larger than a quarter of their grid, a place's heaps are fewer and wider, as deep and as covering.
* The other clouds, layers and ripples, are single clouds of seeded noise cut at the threshold that leaves the map's cover above it, as `CloudField` does. They are cells of the air that overturns in the layer, so three times as wide as the layer is deep, from 1.8 to 24 km (their noise is blended between fixed scales half an octave apart so that it does not shear where the scale changes). Each lies on a flat base and thins from its middle to its edges, the sheets only near their holes. The high clouds are a thin layer of wider ones over them. The noise drifts with the map's wind; every hour a new pattern forms as the old one dissolves, so the clouds move and change without jumping. Rain, or snow where the air is colder than the climate's snow temperature (storms included), falls from the heaps that rain, from the cores of the ripples and from all of the sheets that rain at least `clouds.rain_from_mm_day`, down to the ground.
* `DeepClouds` makes them as blocks: the cells of a `DeepBall` of its own, 6 levels coarser than the world's (cells of some 58 m), chunked as the world's and picked by a `ChunkSelection` all around the eye out to the map's edge, coarser with distance (the cells look at most 20 pixels across); chunks under the sea level, over the highest clouds or off the map are passed over. A cell is cloud where `CloudShape::cells()` makes the weather at its middle at least half as dense as its kind's most, of the genus it gives: in a heap, how deep within its bubbles, cut at the condensation level under it; in a layer, densest in its middle and its core; the noise of a hundred metres or so frays all their edges, so that blocks at the edges are there or not. So a heap is its bubbles stacked in blocks and a layer the blocks of its core. Rain and snow are not cells: their streaks fall around the eye. Each chunk's faces are those of `build_chunk_mesh()`, all translucent, between cells of different contents: only the shell of each cloud, with none on the edges between chunks of different levels, where they would stand within a cloud. A chunk is made again when the weather's clock moved a step of 6 s at the finest level (the time the wind takes to carry a cloud a cell), twice as long at each level coarser, or the map changes, and all are when the chunks picked change. They are made on a thread of their own, on as many as the machine has. Nothing is kept of what is not in the sky around the eye: the same map and time make the same cells, so what comes back into it is as it was.
* Past the map, and over the whole planet once the eye is more than 100 km over the sea (`kFarOnlyM`; from there the map's cells, thicker than the clouds are deep, would hold none: from orbit there were no clouds at all), the far clouds are those of the `CloudField` itself: one layer of blocks from 2 to 7 km over the sea level (`kFarBaseM`, `kFarTopM`), in the chunks of the same ball around 4.5 km, picked all around the eye by a `ChunkSelection` of their own, the horizon hiding what is behind it, with cells half as large as the map's (`kFarPixelsShare`). A column is cloud where the clouds' pattern (`CloudShape::pattern()`, two octaves, at a scale of three cells or 24 km at least) is over the threshold that leaves the field's cover there (`Sample::cover`) above it, of the genus the field's air gives, as the map's; else of the high genus where the high pattern leaves the high cover (`far_chunk_mesh()`). Within the map they are left out while its cells are drawn. They are made with the others, and again when the map is made again (with the field at its time) or the far chunks picked change. From twice the planet's radius over the sea, some 30 far chunks of 0.1 M triangles take 0.17 s; from 1 500 km, some 130 of 0.6 M take 0.5 s.
* The renderer sends a new sky's meshes to the GPU, 48 a frame, and draws the last whole one meanwhile. Its faces are blended over all, after the water and the shafts of light, the farthest chunks first, only those towards the eye, each of the colour and opacity of its genus (a cumulus 0.92 opaque, a nimbostratus 0.95 and dark grey, a cirrus 0.35), lit on its tops and the sides towards the sun and darker under, and they fade into the sky through the air as the ground does. Their shadows are a map 80 km wide around the eye across the sun's rays, of 2048 × 2048 texels of some 40 m, read each on its own so that the shadows have the edges of the blocks, drawn again when the sun has turned 0.002 rad, the eye has gone 10 km or the sky has changed: the faces drawn into it from the sun, what each lets through multiplied (0.8 of its opacity taken), and the lowest and highest of them kept; a point under them gets what they let through, one over them all of the sun, one between them some. The ground, the water, the clouds' own faces and the shafts of light are lit by it. The clouds over the eye towards the sun take its light from the ground and the water out of the map (followed 40 km through their columns; a fifth of it still comes through the thickest) and the sky turns grey with the cover around the eye; under rain or snow, streaks of it fall around the eye with the wind, fixed to the world in a box 40 m wide, unless something stands less than 40 m over the eye.

On the Earth with the default parameters and 11 threads, at the start, the sky under the nimbostratus of the default place has 734 chunks, 384 with clouds, of 3.2 M triangles, made in 1.5 s; a frame takes 10.2 ms in all with the GPU's (an RTX 3060 for a laptop, a window of 1360 × 860) rather than 7.7 without clouds in `--benchmark`. Under the cumulus of 12° N 150° W, 724 chunks, 530 with clouds, of 3.1 M triangles made in 1.6 s, and 14.8 ms rather than 11.8. The first sky's size is printed at the start.

| Keys | |
|---|---|
| mouse | look around |
| `Esc` | show the controls below, with the cursor free to click them: the view stops following the mouse; again, hide them and look around |
| `W` `A` `S` `D`, `Space`, `C` | move, up, down (`Shift`: 8 times faster; the wheel sets the speed) |
| `G` | walk on the ground, falling and jumping (`Space`; it starts so), or fly |
| `PageUp` / `PageDown` | zoom in and out, as binoculars do: up to 60 times, from 60° to 1° across; the mouse turns as many times less (on the surface; `--zoom` to start zoomed) |
| `O` | to orbit and back to where the eye was (see below) |
| left click | dig a ball 1.5 m wide where the centre of the view meets the ground, up to 12 m away |
| right click, middle click | put rock or water there |
| `T`, `Y` | the time later or earlier, an hour a second (else it goes on as the clock's) |
| `N` | the music of the season under the eye on or off (off at the start; see below) |
| `F5` | save the edits (also on leaving) |
| `surface / orbit` switch at the top left | as `O`; the `zoom` slider under it sets, in orbit, the height over the sea and, on the surface, the binoculars' zoom (log scale, nearer or bigger to the right; the wheel over it moves it a twentieth) |
| the cross at the top right | leave, saving the edits |
| the icon beside it | open or close the panel |
| the question mark beside that | show or hide these keys, where the panel is |
| `F12` | screenshot |

The switch and the zoom (`DeepCameraControls`, `deep_panel.*`) are clicked, as the panel is, once `Esc` has shown them; otherwise none of them is on the screen. The zoom asks `DeepOrbit::set_height()` for a height between twice `deep.sky_m` and 20 radii, which the orbit eases to as it does for the wheel.

With the binoculars the window shows things up to 60 times bigger, but no nearer. Its chunks are picked for a field of view that narrows only as the square root of the zoom (`DeepCamera::detail_fovy()`): with the full zoom the far cells look up to eight times larger than without it. Along the horizon, detail for the full zoom asked for tens of thousands of chunks, which never got made. What is picked all around the eye, the backdrop and the clouds, keeps the detail of the view without a zoom (`wide_fovy()`), so the far clouds show their blocks. On the Earth, from 30 m over the ground and looking at the horizon, the window picks some 1 400 chunks without a zoom, 2 100 at 5 times, 3 100 at 20 and 3 900 at 60. Going to orbit leaves the zoom, and coming back takes it up again.

The panel (`DeepPanel`, `deep_panel.*`) opens just under its icon at the top right; the lines of text (the frame's numbers, the date, the climate and the weather) are at the bottom left, taken again five times a second. Its icon, the exit icon in the corner right of it, the help icon left of it and the camera's switch and zoom are shown only after `Esc`, which frees the cursor to click them; `Esc` again hides them, closes the panel and takes the cursor back for looking around. It has sliders, which the wheel over them also moves a step:

* **Time.** How fast the time runs, from 1 to 10 000 times the clock's; at the left end it stands still.
* **Music.** A switch, as `N`: the music of the seasons, Vivaldi's Four Seasons, one concerto for the season of the hemisphere under the eye (`viewer/src/music.*`). Its files are in `viewer/assets/music` (or `assets/music` next to the installed program), which `viewer/assets/fetch_music.sh` downloads (about 43 MB, see `NOTICE`): a folder per season whose files are played in the order of their names, or one file. A new season is heard once it has lasted two seconds, so the time running fast does not jump from one to the next, and the old one fades out as the new one fades in. Without the files, or without an audio device, it is silent; there is none in `--screenshot`, `--benchmark` and `--deep-turns`.
* **Frames.** `deep.max_fps`, from 30 to 240 a second; at the left end, as many as the screen shows. It says how many a second the screen's pace makes of it, and one in how many refreshes.
* **Water and air.** The four `deep.view.*`, changed while dragging.
* **Detail.** `deep.pixels` and `deep.cloud_pixels`.
* **Terrain.** `deep.terrain.detail_amplitude_m` and `detail_wavelength_m`, `deep.mountains.amplitude` and `ridges`, `deep.caves.depth_m`, and `deep.rivers_m3s` (none at the left end).

Time, music, frames, water and air change at once. Detail and terrain have amber tracks and wait for the `Apply` button: until then their values are amber, marked `*`, and the panel says that changes wait. `Apply` is dim while nothing waits. With only the detail changed, it picks the ground's chunks and makes the sky again. With the terrain changed, it makes the ground again: a new `DeepWorld` (its rivers laid again, or read from the cache), its sky and its meshes on the GPU. This takes the frame it is clicked in, about 4 s with the rivers laid out. The eye keeps its height over the new ground. The edits are saved first. The edits of `deep.edits` belong to one ground: a folder that holds some refuses another ground, and then the old world stays and the panel says so.

Its `Save` button writes every parameter, the planet's and the deep planet's as the sliders have them (applied or not), to `planet.params` in the current folder, and the edits (kept only with `deep.edits`). The line under the buttons says what was saved or made again. `--params planet.params` starts from them the next time.

Neither flying nor walking goes into a cell that is not air or water, edits included. In orbit (`O`, or `--deep-orbit` to start there) the eye looks straight down at the planet's centre with the north up, over the place it left, and goes out to twice the planet's radius over the sea, where all of it is in view (`DeepOrbit`, `deep_controls.*`); the mouse drags the planet round under it and `W` `A` `S` `D` move it north, west, south and east, the slower the nearer, and the wheel brings it nearer or farther, from twice `deep.sky_m` over the sea, over the clouds, to 20 radii. It eases to where it is asked in about a tenth of a second, and keeps within 1° of the poles. It neither digs nor builds; `O` again puts the eye back where it was. On the Earth, with the default parameters, a 1360 × 860 window and 11 threads, from 1.7 m over the ground some 1 300 chunks and 5 to 6 M triangles are drawn (130 MiB on the GPU, 155 MiB held by the store), all ready 1 to 2 s after the start; from 1500 m, 900 chunks and 4.9 M triangles. Digging changes some 50 cells in 25 ms and their meshes are made again in 7 ms.

### Viewer sources

`viewer/src/` holds, by layer:

| Files | What they do | Needs a window |
|---|---|---|
| `deep_world.*`, `deep_camera.*`, `deep_controls.*`, `mesh_residency.*`, `latest_only.hpp` | The world: its chunks picked and made on threads, its camera, how it flies, walks and orbits, digging, and which meshes stay on the GPU | no |
| `deep_weather.*`, `deep_heaps.*`, `deep_clouds.*`, `atmosphere.*`, `calendar.*` | Its weather as cells (the clouds, their heaps, the rain and snow), the colours of its sky, and the calendar and clock | no |
| `deep_params.hpp`, `parameter_file.*`, `gpu_choice.*` | Its parameters, by name and in files, and the GPU to draw on | no |
| `deep_panel.*`, `options.*`, `ui.hpp` | The panel (its icon, sliders and Apply and Save buttons) and the camera's switch and zoom, with their mouse and drawing, and the command line | no (raylib, but no window) |
| `deep_renderer.*`, `shader_program.*`, `gl_calls.*`, `screenshot.*`, `assets.hpp`, `music.*`, `deep_app.*`, `main.cpp` | The meshes on the GPU and how they are drawn, the music of the seasons, the window and its loop, and the program's start | yes |

The shaders are GLSL files in `viewer/shaders/`, one per program and stage, plus `deep_air.glsl` and `deep_shadows.glsl`, which the others use. `viewer/cmake/embed_shaders.cmake` writes them into a generated header, `shaders.hpp`, when they change, so the viewer needs no files to find them.

The tests in `viewer/tests/` follow these layers; those of the weather share a coarse planet, built once per run.
