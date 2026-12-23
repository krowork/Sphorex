# The grid

Part of the [Sphorex reference](REFERENCE.md).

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

**The faces of a chunk** (`deep_mesh.hpp`). `build_chunk_mesh` gives a chunk's faces (`ChunkMesh`), only those between cells of different contents. A `ContentKind` says what each byte is to the eye, empty, translucent or opaque; a face between two cells, unless both are empty or both opaque (nothing would see it), belongs to the stronger (opaque over translucent over empty, then the higher byte), faces the other and carries its contents. Opaque and translucent faces are in lists apart, as the water is drawn after the rest, from both sides and blended: how much of what is behind it shows is the renderer's, `exp(−σ·d)` over the way `d` through it, from the depth of what was drawn before. A chunk is meshed alone, from its cells and those around it of its level (`ChunkHalo`: over and under each column, and across the chunk's edges, `cell_across`), so that it does not wait for its neighbours, which may be of other levels or not drawn at all. On a chunk's boundary a face is made by the chunk of the stronger cell and, if it is opaque, by the other's as well, so a neighbour passed over as uniform leaves no hole; a translucent one by its own chunk only, so that none is blended twice. Where the chunk next to it is of another level the ground lies a little higher or lower, and skirts cover the gap: along the chunk's edges a wall goes `ChunkMeshOptions::skirt_cells` (2) cells down under each opaque cell of the ground that has an opaque one across. The sea's top lies on the boundary of the layers nearest to its level, so in chunks of different levels at different heights, with a step between them through which the floor shows, as a dark line along the limb from orbit. Given the sea's radius (`ChunkMeshOptions::sea_radius`, which the deep viewer's store passes), the vertices of the translucent faces within half a cell of it are moved onto it, in chunks of cells `sea_cell_m` thick or more (4 m in the viewer: near the eye the sea is as its cells are). The columns of every chunk of a level meet the same way (`chunk_topology`, made once: which column is across each edge, and the chunk's 192 edges). Positions are floats relative to the chunk's `origin`, for an eye anywhere on a planet; a `ChunkVertex` is 16 bytes, its normal and contents packed in 32 bits. The triangles under and over the cells share their corners, with the sphere's normal there, and the walls theirs with the walls next to them, over and under them where they are the same to the bit (their own normal, and contents). In each list the faces over the cells come first, then those under them, then the walls, each in the order they were made (`ChunkMesh::Caps`, with how far their planes lean from the sphere's, by the cells' size): an eye under all of a chunk sees none of those over it, and one over all of it none of those under, so the renderer leaves them out by ranges of indices, the clouds' tops from the ground and their bottoms from orbit. The opaque walls, all upright, go in eight groups by the way they face around the up (`ChunkMesh::opaque_walls`, each with its axis and how far its walls turn from it; the cells' edges run four ways): from the eye, `walls_facing_away()` tells which groups face away from it wherever they are in the mesh, which the renderer leaves out too, as the GPU would, about a third of the ground's walls; it draws what is left of a chunk in one call. The translucent walls, blended in their order, stay as they were made. The mesh also tells how far its vertices reach from its origin and the least and most radius among them (`reach_m`, `lowest_m`, `highest_m`), measured as it is made, so that the renderer, which culls by them, need not go through its vertices on the main thread. A chunk at the ground takes 1.4 ms to mesh: some 5 000 triangles over some 4 000 vertices, 100 to 250 KiB. `PackedCells` keeps a chunk's cells in runs, a few for each layer at the ground and one for a uniform chunk.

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
  deep_ball.hpp     DeepBall: a ball of cells of a metre on a planet, by DeepCellId and ChunkKey; fine_triangle_area; ChunkCells, PackedCells
  deep_view.hpp     ChunkSelection: the chunks of a DeepBall an eye needs, update by update
  deep_mesh.hpp     build_chunk_mesh: the faces between the contents of a chunk, with its halo and skirts
  ball_layout.hpp   the shells of a ball and their depths: BallShells, mean_edge_angle, ball_shell_count, ball_depth_starts, kMaxDeepDepth
  sphere_field.hpp  SphereField: a value at the vertices of one depth, read at any direction and bounded over any triangle
  grid.hpp          base triangles, locate_surface, surface_index, edge_neighbors, SurfaceTiling, SurfaceMesh, VertexField, RadialLayers, VolumeCell, Grid, point_to_cell
  view.hpp          what an eye sees and how finely: Patch, View (window and horizon culling), detail_level, CoarseLevel
  progress.hpp      Progress, ProgressSpan, ProgressStages: how far a long build has gone, read or cancelled from another thread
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
src/sphorex/        implementations, in the same folders; the detail.hpp files hold the helpers of their sources,
                    and parallel.hpp, simd.hpp and whole_files.hpp, not public, the loops on threads, the loops of
                    several cells at once and the files read and written whole
tests/              unit tests (own micro-framework, no dependencies)
  test_framework.hpp, test_main.cpp  the micro-framework and its runner (filter, --list, --only)
  discover_tests.cmake  makes each TEST_CASE a ctest test of its own
  test_*.cpp          one file per component of the core (grid, math_geo, cell_id, deep_ball, deep_view, deep_mesh, sphere_field, view, random, progress) and per model
  *_fixtures.hpp      what they share: random directions on the sphere, and the planets of the climate tests
examples/           deep.params: every parameter of a deep planet at its default
viewer/             optional raylib viewer of the deep planet (see Viewer sources)
  src/                the world, its weather, the maps of its climate, the app, the panel and the renderer
  shaders/            the renderer's GLSL, embedded in it at build time
  cmake/              embed_shaders.cmake, which embeds them
  tests/              tests of the world, the weather, the panel and the options, without a window
  assets/             the map of the stars, and fetch_music.sh, which downloads the music of the seasons into music/
docs/               this reference, its images, and make_images.sh, which takes them again with the viewer
```
