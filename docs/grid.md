# The grid

Part of the [Sphorex reference](REFERENCE.md).

## Geometry

| Level | Cells | Description |
|---|---|---|
| Octants | 8 | Sign of (x, y, z). bit0 = x<0, bit1 = y<0, bit2 = z<0 |
| Base triangles | 48 | 6 congruent right triangles per octant (90°–60°–45°) |
| Depth `n` | 24·2ⁿ | The quads: recursive bisection of every triangle, and the triangles two by two |

**Base triangles.** Each octant is split using three kinds of point: its centre `C = normalize(±1,±1,±1)`, the axis vertices `V_i`, and the geodesic midpoints `M_ij` of its edges. The midpoints are computed with `slerp`. The result is the spherical projection of the disdyakis dodecahedron.

Triangle `t` covers the directions with `|d_i| ≥ |d_j| ≥ |d_k|`. Finding the base triangle therefore only requires comparing coordinates, with no trigonometry and no polar coordinates. This avoids singularities at the poles.

| t | 0 | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|---|
| (major, middle) | (x,y) | (y,x) | (y,z) | (z,y) | (z,x) | (x,z) |

**Bisection.** A triangle `(a, b, c)` is always split at the geodesic midpoint `m` of edge `b–c`. The children are `(m, a, b)` and `(m, c, a)`. This is the *newest vertex bisection* scheme: the new vertex becomes the apex.

In the base triangles, `a` is the right angle and `b–c` is the hypotenuse. The first split is therefore exactly along the longest edge. Every triangle keeps a counter-clockwise orientation as seen from outside.

<p align="center"><img src="images/grid-triangles.svg" alt="The quads of depths 0, 1, 4 and 7 over the sphere, with the corners where only three meet marked" width="100%"></p>
<p align="center"><sub>The quads of depths 0, 1, 4 and 7. Each is two triangles, which share the dashed edge. In red, the corners of the cube, where three quads meet instead of four, at every depth.</sub></p>

**Exact measures:**

- **Spherical area:** Van Oosterom–Strackee formula.
- **Area centroid:** computed from the first moment `∫ n dΩ = ½ Σ θ_e n̂_e`, a closed-form expression obtained via Stokes' theorem.

## Quads

Every triangle shares its hypotenuse, the edge bisected next, with another of its depth: the two make a quadrilateral, nearly a square, and the quads of a depth cover the sphere edge to edge ([`quad_grid.hpp`](../include/sphorex/quad_grid.hpp)). There are 24·2ⁿ at depth `n`: at even depths, 4^(n/2) in each quarter of the 6 faces of a cube, and at odd ones the same turned by 45°, in each quarter of the 12 faces of a rhombic dodecahedron. Two depths finer each is parted into four, so a quad is a base and two bits a step, which of the four (`QuadPath`). Four meet at every corner, but three at the 8 corners of the cube. There, in the middle of each octant, the angles are of 120° at every depth, even or odd, and nowhere else are more or fewer than four; the areas of the quads of a depth differ by some 5 % at most. Their corners are the triangles', to the bit.

Everything is made of them: the cells of a metre, the columns, the mesh of the climate and of the clouds, the samples of the plates, the lakes and the cells the rivers run over, and the places of the trees.

`quad_across` gives the quad across an edge from its path alone, exactly, at any depth, `quad_holding` the one that holds a direction, and `quad_of` and `triangles_of` go from the triangles to the quads and back. Only the depths of one parity nest: a quad may lie across two of a coarser depth of the other, but each of its two triangles is within one (`quads_over`).

**Between the corners.** What is known at the corners of a quad is bilinear within it: `SphericalQuad::place` gives where a direction is in it, as `x` and `y` from 0 to 1, by where its ray meets the bilinear patch of the corners. On an edge that depends on its two ends alone, so a field is continuous from quad to quad; and along any great circle `x` and `y` only grow or only fall, so over any part of a quad the field lies between its values at the extremes of the places of the part's corners. The plates' relief and `SphereField` are bounded by that.

## The deep ball

With one depth from the surface to the centre, cells would narrow towards it. A `DeepBall` changes depth with the radius: it keeps its cells about as thick as they are wide everywhere, down to its centre, and holds nothing per cell, so it can be a planet of cells of a metre ([`deep_ball.hpp`](../include/sphorex/deep_ball.hpp)).

<p align="center"><img src="images/deep-ball.svg" alt="A quarter of a deep ball cut through its centre: shells of one thickness whose cells widen in steps towards the centre" width="90%"></p>
<p align="center"><sub>A deep ball cut through its centre: shells of one thickness, whose cells keep about as wide as they are thick down to the core.</sub></p>

**Shells.** Its `M` shells are linear in `[0, R]`, all of one thickness, and each has its own depth: the one whose mean edge at the shell's middle radius is nearest to that thickness. The depth drops by one each time the radius shrinks by √2, from `depth` in the outermost shell down to 0 in the core, 24 pyramids meeting at the centre. The shells of one depth are its band ([`ball_layout.hpp`](../include/sphorex/ball_layout.hpp)).

| `depth` | 4 | 9 | 12 | 16 | 45 |
|---|---|---|---|---|---|
| Shells | 5 | 28 | 77 | 307 | 7.1 million |

At depth 45 the Earth has cells 0.9 m thick and some 0.8 m wide, and 8.4·10¹⁴ of them in each of its outer shells; its band reaches 1 013 km down. The depth goes up to 54 (`kMaxDeepDepth`). Its cells are addressed as `DeepCellId`: base quad, depth, a 64-bit path and a 32-bit shell. `locate` finds the cell holding a point. At such depths the usual formulas for areas and the sides of points lose their precision, so the deep ball has its own, taken on differences (`fine_triangle_area`, `fine_contains`).

**Chunks.** The cells are worked on in chunks (`ChunkKey`), of the same size at every level of detail: at level ℓ a cell is 2^ℓ cells of the ball wide and thick, and a chunk holds 64 × 64 columns of such cells over 32 layers, 131 072 cells, about 50 m across on the Earth at level 0. A chunk never mixes depths. A chunk of level ℓ is made of up to 8 of level ℓ − 1 (`child_chunks`) and lies in one of level ℓ + 1 (`parent_chunk`), and so are its cells (`child_cells`, `parent_cell`). `geometry` gives a chunk's quad, shells, columns and an origin for local positions, which on the Earth keep a nanometre and fit in floats.

**Whole cells.** A cell is the whole block over its quad and holds one content, a byte: the ground goes up in steps of a cell, and two cells beside each other, or one over the other, always touch.

**The chunks an eye needs.** A `ChunkSelection` keeps the chunks to hold for an eye and gives, on each `update`, those that came in (the nearest first) and went out ([`deep_view.hpp`](../include/sphorex/deep_view.hpp)). It walks the chunks from the coarsest level down, and splits a chunk while its cells look larger than `LodSettings::pixels` from the eye; a chunk split stays split until its cells look a share (`hysteresis`) smaller, so that one on the edge does not come and go from frame to frame. Past `full_m` from the eye the cells may look larger, in proportion to the distance, up to `far_coarser` times. A `ChunkClassifier` says which chunks are all air, all rock or all water without generating them, and those are passed over with everything in them; with a `View`, so is what it does not see. The chunks selected never overlap.

**The faces of a chunk.** `build_chunk_mesh` gives a chunk's faces, only those between cells of different contents, opaque and translucent in lists apart, as the water is drawn after the rest and blended ([`deep_mesh.hpp`](../include/sphorex/deep_mesh.hpp)). A chunk is meshed alone, from its cells and those around it (`ChunkHalo`), so that it does not wait for its neighbours, which may be of other levels or not drawn at all; a neighbour passed over as uniform leaves no hole. Where the chunk next to it is of another level the ground lies a little higher or lower, and skirts cover the gap. Leaves have no skirts, which would shine in their shade: a chunk closes its own at its edges (`ChunkMeshOptions::leaves`). The sea's top is put where the finest cells keep it, in chunks of all levels, so that chunks of different levels meet without a step; so is a lake's (`ChunkHalo::still`); and a river's bed, which the coarse cells make deeper for its water to show, is drawn as deep as it is (`ChunkHalo::beds`). Each vertex of an opaque face also tells how closed its corner is, from 0 to 3, by which of the cells around it on the side the face looks to are solid (`ChunkVertex::occlusion`), for the corners to be drawn darker; the halo has the cells over the chunk's edges and beyond its corners too, so the shade goes on from one chunk to the next. The faces are ordered and grouped so that the renderer can leave out, by ranges, those that face away from the eye. `PackedCells` keeps a chunk's cells in runs, a few for each layer at the ground and one for a uniform chunk.

## What an eye sees

`view.hpp` culls geometry in patches, cones from the origin with their radii, against a `View`: an eye, the four sides of its window and an opaque ball around the origin, which hides what is over its horizon ([`view.hpp`](../include/sphorex/view.hpp)). `nearest_distance` gives how near the eye gets to a patch and `pixels_per_radian` how large the window shows it: a `ChunkSelection` splits its chunks by them, down to cells of 3 pixels by default (`kDetailPixels`). Nothing in it depends on how the geometry is drawn.

## What it costs

On the Earth at depth 45, with the ground as the only change of contents, a 1080-pixel window 60° high and 3-pixel cells, an update of a `ChunkSelection` takes:

| Eye over the ground | 2 m | 300 m | 20 km | 20 000 km |
|---|---|---|---|---|
| Chunks in view | 1 380 | 1 398 | 684 | 56 |
| Chunks looked at | 7 256 | 7 344 | 4 360 | 2 560 |
| Time | 4.4 ms | 4.4 ms | 2.7 ms | 1.7 ms |

All round the eye, without a view, it is 12 000 chunks from 2 m up, about 800 at each level from 0 to 14; walking 100 m along the ground changes some 190 of them, and back and forth by a metre none.

A chunk at the ground takes 1.4 ms to mesh: some 5 000 triangles over some 4 000 vertices, 100 to 250 KiB.

## `CellId` (uint64)

```
 63..58   57..52   51..40   39..0
 base     depth    shell    path
 6 bits   6 bits   12 bits  40 bits
```

- `base` is a quad of depth 0 (0 to 23) at even depths, and of depth 1 (0 to 47) at odd ones.
- `path` stores which quarter was taken at each step, two bits a step, the first highest, in its low `quad_bits(depth)` bits. Hence `parent = path >> 2`, two depths coarser, and `child(k) = path << 2 | k`.
- Limits: depth ≤ 40 and 4096 shells.
- Sorting by `raw()` groups cells by base → depth → shell → path.
- `~0` is the invalid ID.
- `to_string()` gives a readable form, e.g. `B17.D4:12.S2`: base 17, depth 4, quarters 1 and 2, shell 2.

## Layout

```
include/sphorex/
  the core (target sphorex::sphorex), in three layers, each on top of those before it:
  · base: nothing of cells
  types.hpp         Vec3, Vec2
  index.hpp         ColumnIndex, MeshCellIndex: indices of one kind, apart from the other
  math_geo.hpp      slerp, spherical area, latitude, tangent frame, SphericalTri (bisect, contains, centroids)
  random.hpp        seeded hashing and draws, the same on every platform: mix64, derive_seed, Random
  progress.hpp      Progress, ProgressSpan, ProgressStages: how far a long build has gone, read or cancelled from another thread
  work_pool.hpp     WorkPool: threads shared by work of several kinds, each taking the most urgent there is
  · grid: the sphere and its columns
  cell_id.hpp       compact CellId
  grid.hpp          base triangles, locate_surface, surface_index, edge_neighbors, SurfaceTiling, SurfaceMesh, VertexField
  sphere_field.hpp  SphereField: a value at the vertices of one depth, read at any direction and bounded over any quad
  quad_grid.hpp     the quads of two triangles: SphericalQuad, QuadPath, path_quad, quad_of, triangles_of, quad_across, quad_holding, quads_over
  view.hpp          what an eye sees and how finely: Patch, View (window and horizon culling), nearest_distance, pixels_per_radian
  · deep: the ball of cells of a metre
  ball_layout.hpp   the shells of a ball and their depths: BallShells, mean_edge_angle, ball_shell_count, ball_depth_starts, kMaxDeepDepth
  deep_ball.hpp     DeepBall: a ball of cells of a metre on a planet, by DeepCellId and ChunkKey; fine_triangle_area; ChunkCells, PackedCells
  deep_ray.hpp      DeepRay: the cells of a DeepBall a ray goes through, one by one
  deep_view.hpp     ChunkSelection: the chunks of a DeepBall an eye needs, update by update
  deep_mesh.hpp     build_chunk_mesh: the faces between the contents of a chunk, with its halo and skirts
  sphorex.hpp       umbrella header
  terrain.hpp       umbrella header of terrain/
  terrain/          plates, relief and sea (target sphorex::terrain)
    noise.hpp         seeded 3D gradient noise
    tectonics.hpp     random plates, boundary classification and relief
    column_planet.hpp the relief in columns, and the sea over it: ColumnTerrain, ColumnPlanet, SeaLevel
    deep_cover.hpp    what stands on the ground of a DeepTerrain, level by level: DeepCover
    deep_terrain.hpp  the ground of a DeepBall, chunk by chunk and level by level, from the parts below: DeepTerrain
    deep_terrain_params.hpp  its parameters
    deep_relief.hpp   how high its dry ground is: the plates, the detail and the valleys: DeepRelief
    deep_caves.hpp    the caves under it: DeepCaves
    deep_geology.hpp  the rocks under it, by the plates, with their strata and ores: DeepGeology
    deep_material.hpp what its cells hold, how heavy and strong it is, and the top of the ground: DeepMaterial, Matters, DeepSurface
    deep_valleys.hpp  valleys that water cuts into the ground of a DeepTerrain: DeepValleys, carve_valleys()
    deep_waters.hpp   rivers and lakes cut into the ground of a DeepTerrain: DeepWaters
    deep_edits.hpp    edits to its cells, worked out at every level and saved chunk by chunk: DeepEdits
    water_flow.hpp    the water that runs into the cells an edit opens: WaterFlow
    cell_bond.hpp     whether two cells beside each other are joined, by what they hold: material_bond()
    cell_fall.hpp     the cells that fall once an edit leaves nothing to hold them up, and the trees that turn over, with what they bring down: CellFall, turned_cells()
    chunk_store.hpp   the chunks an eye needs, generated on threads, with the edits, kept while there is room: ChunkStore
    memory_limits.hpp how much of both to keep, by how fine the cells are: chunk_capacity_bytes(), piece_capacity_cells()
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
    deep_planet.hpp   a whole deep planet from its configuration, and its parameters by name: build_deep_planet()
    named_values.hpp  fields set by name from text, each within its range
    deep_climate.hpp  the climate of the models at any place and height, for a DeepTerrain: DeepClimate
    deep_rivers.hpp   the rivers and lakes of the models for a DeepTerrain: deep_waters()
    deep_surface.hpp  the top of the ground of a DeepTerrain from the biomes: BiomeSurface
    ground_cover.hpp  which of them stands where over a planet: GroundCover
    ground_pieces.hpp what stands on it, of cells: piece_cells()
    piece_catalogue.hpp  which pieces there are and where each grows: PieceCatalogue
    piece_modelling.hpp  the solids and stems they are modelled with
src/sphorex/        implementations, in the same folders; the detail.hpp files hold the helpers of their sources,
                    and parallel.hpp, simd.hpp, whole_files.hpp and disk_cache.hpp, not public, the loops on threads,
                    the loops of several cells at once, the files read and written whole and those of the cache
  procgen/          the pieces: piece_kinds.hpp and ground_pieces.cpp have the table of the library's kinds,
                    tree_designs.cpp and low_designs.cpp a design for each, tree_ages.cpp the trees at other ages and
                    without leaves, piece_cells.cpp makes their cells, and piece_models.cpp keeps those a GroundCover copies
tests/              unit tests (own micro-framework, no dependencies)
  test_framework.hpp, test_main.cpp  the micro-framework and its runner (filter, --list, --only)
  discover_tests.cmake  makes each TEST_CASE a ctest test of its own
  test_*.cpp          one file per component of the core (grid, math_geo, cell_id, deep_ball, deep_ray, deep_view, deep_mesh, sphere_field, view, random, progress) and per model
  *_fixtures.hpp      what they share: random directions on the sphere, and the planets of the climate tests
examples/           lava_planet.cpp, mushroom_wood.cpp: planets with a ground and trees of one's own; viewer_mushrooms.cpp: the latter in the viewer; deep.params: every parameter of a deep planet at its default
viewer/             optional raylib viewer of the deep planet (see Viewer sources)
  src/                the world, its weather, the maps of its climate, the app, the panel and the renderer
  shaders/            the renderer's GLSL, embedded in it at build time
  cmake/              embed_shaders.cmake, which embeds them
  tests/              tests of the world, the weather, the panel and the options, without a window
  assets/             the map of the stars, the themes, the recordings of the steps, and fetch_music.sh, which downloads the music of the seasons into music/
docs/               this reference, its images, make_images.sh, which takes them again with the viewer, and
                    make_diagrams.py, which draws its diagrams
```
