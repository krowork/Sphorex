# Terrain

Part of the [Sphorex reference](../REFERENCE.md).

The terrain is made in two scales. `TectonicPlanet` and `ColumnPlanet` make the whole planet from its plates, in columns some hundreds of kilometres wide, for the climate and the view from orbit. `DeepTerrain` gives the ground of a `DeepBall` at true scale, cells of a metre, chunk by chunk and level by level, from the same plates. Each header says how its part works; here is what each does and the numbers to set it with.

## The planet

1. **Plates.** `plate_count` random centres (spread with best-candidate sampling) form a weighted spherical Voronoi diagram. Weights (`plate_size_variation`) give plates of different sizes and a noise warp (`boundary_warp`) makes the boundaries irregular. Whole plates are marked continental until their area is as close as possible to `continental_fraction`.
2. **Boundaries.** Plates do not move. Each one gets a random rotation that is only used to classify the boundary with its neighbour: convergent, divergent or transform (`transform_ratio`).
3. **Relief.** The base level depends on the crust, undulates at a large scale (`continental_variation_km`, `oceanic_variation_km`: lowlands, plateaus, shallow and deep basins) and blends across continent/ocean boundaries (`margin_width_km`). The undulation keeps elevations spread out, so every sea level floods a different share of the surface. Each boundary adds a feature that depends on the crust on both sides: collision ranges, trench + volcanic arc, trench + island arc, mid-ocean ridge (subsiding with √distance), rift valley or a low transform ridge. Every height, width and offset is a field of `ReliefParams`, in km. `speed_influence`, `feature_variability` and `roughness_km` control how uniform the result is ([`tectonics.hpp`](../../include/sphorex/terrain/tectonics.hpp)).
4. **Hotspots.** `hotspots.count` (40) points fixed under the plates raise volcanoes through the oceanic ones, one every `interval_myr`. The rotation of its plate carries each away from its hotspot at `speed_km_per_myr`, and it sinks with the square root of its age (`sinking_km` in 10 million years): a chain along a circle round the plate's pole, islands first and seamounts further on. A slow plate leaves its volcanoes on top of each other, a larger island. A volcano's top does not depend on how deep the sea floor is under it. Under continents hotspots raise nothing; with `count` 0 there are none (`HotspotParams`).
5. **Columns and sea.** `ColumnPlanet` samples the relief once in each column, the triangles of `grid.depth`, and a column is sea where its elevation is under the sea level. Set `fit_elevation_range` to `false` to clamp the relief to a fixed `[min_elevation_km, max_elevation_km]`. The sea stands exactly at the elevation asked, or where it floods the share of the surface asked, to within half a column ([`column_planet.hpp`](../../include/sphorex/terrain/column_planet.hpp)).

<p align="center"><img src="../images/orbit-terrain.jpg" alt="The default planet from orbit without its clouds: a continent of forests, grasslands and deserts in a deep blue ocean" width="45%"></p>
<p align="center"><sub>The plates of the default planet from orbit, without clouds: a continent and its shelves in the ocean, coloured by the biomes of its ground.</sub></p>

## The deep ground

`DeepTerrain` gives the ground without holding the planet: its elevation over the sea level at a direction and a level of detail, and the cells of any chunk ([`deep_terrain.hpp`](../../include/sphorex/terrain/deep_terrain.hpp)). It is made of parts that can also be used on their own: `relief()`, how high the dry ground is (`DeepRelief`, [`deep_relief.hpp`](../../include/sphorex/terrain/deep_relief.hpp)), and `caves()`, the tunnels under it (`DeepCaves`, [`deep_caves.hpp`](../../include/sphorex/terrain/deep_caves.hpp)); the waters and the cover are given to it. Its parameters are those of `DeepTerrainParams`; in the viewer, `deep.terrain.*`, `deep.mountains.*`, `deep.regions.*` and `deep.caves.*`, and the valleys' `deep.valleys.*`.

* **The plates' relief** is sampled at the vertices of triangles about `tectonic_spacing_km` (15 km) across and interpolated within each. Their relief jumps by kilometres where two plates meet, which a metre apart would be a cliff kilometres high: so the jumps become slopes across one triangle.
* **The detail** is a sum of octaves of gradient noise from `detail_wavelength_m` (50 km) down, each half as long and `detail_gain` (0.6) times as high as the one before, from `detail_amplitude_m` (400 m). A level keeps the octaves at least twice as long as its cells: the coarse levels are the fine ones with their smallest waves left out, so the ground does not move as the eye comes nearer, it only gains detail.
* **In the mountains** the detail is higher, rougher and ridged (`DeepMountainParams`). How much of a mountain a place is comes from what a convergent boundary raises the plates there (all of it from `uplift_km`, 2 km), so it is the same at every level. There each octave is partly (`ridges`, 0.75) ridged, with sharp crests and rounded hollows between them; the octaves of a kilometre or more grow by `gain` (0.7), those shorter than `fine_wavelength_m` (1 km) by `fine_gain` (0.4), so the ranges are rough and the ground under the feet no steeper than a slope of rock; and the whole detail is `amplitude` (7) times as high. `amplitude` 1, `ridges` 0, and `gain` and `fine_gain` as `detail_gain` leave them as the rest.
* **Out of the mountains** the ground goes by regions (`DeepRegionParams`), told apart by a field of noise whose longest wave is `wavelength_km` (2 000 km): plains, where the detail is `plains` (0.1) times as high; hills, with the detail as it is; and old massifs, which are partly (`massifs`, 0.45) mountains: higher, ridged and no steeper under the feet for it. The land there rises and falls, within 5 km of a place, by some 30 m in the flattest twentieth of it, 180 m in the middle and 640 m in the roughest twentieth; without regions (`plains` 1, `massifs` 0), by 130, 200 and 310 m.
* **The cells.** Each cell is rock under the ground, water under the sea level and air over both, by its middle. The ground is taken at the corners of the columns, where the columns and the chunks that share one agree on it: a cell is of the ground if the ground at any of its corners is over its middle, and its top is lowered at the others, a slope (its shape, [`cell_shape.hpp`](../../include/sphorex/cell_shape.hpp); `top_shape`). So the top of the ground is the plane through its corners' heights rounded to the cells, with no step where it rises a cell or less from one corner to the next; where it rises more, it goes up in steps of slopes. Its water is the lowest at its corners. But in coarse cells (4 m thick or more), the sea keeps a cell wherever its floor is under it, so that a shallow sea does not turn to floor from afar, nor most of the oceans from orbit. So does a lake at its own level, in all the cells but the finest.
* **Valleys** (`DeepValleys`, [`deep_valleys.hpp`](../../include/sphorex/terrain/deep_valleys.hpp)). Noise makes hollows that lead nowhere; water makes valleys that run into each other down to the sea. `carve_valleys()` takes the long waves of the ground (5.6 km or more) at nodes `spacing_km` (2.25 km) apart, on the six faces of a cube, and runs water over them twice: a flood from the sea finds the way down from each node, the land upstream of each is added up, and each is lowered towards the one it drains to, the more the more land it drains (the stream power law; `cut`, 1.5). Hollows are filled, but those 400 m deep or more, left for the lakes. The ground between the nodes is a smooth surface, so it has a slope everywhere, and down it run the gullies: six octaves of furrows from 3.5 km wide, `gullies` (0.12) times as deep, each half as wide as the one before and down the slope that it left, so that they branch. The shorter waves of the detail stay over them, `rough` (0.15) times as high in the mountains and half as high out of them. From 20 to 300 m under the sea it all fades into the ground without valleys. On the Earth of the defaults that is 45 million nodes, carved in some 30 s with 1.2 GB at most and kept in 90 MB, in a cache file of as much. A `DeepTerrain` without `DeepValleys` (`deep.valleys.carved = false` in the viewer) is the ground of the plates and the detail alone.
* **The sea** is the sphere of `planet_radius_km`, and it stands at `sea_level_m` on the plates' relief: the elevations are given over it, so the same plates can be under any sea. The relief can also be clamped to `[lowest_relief_m, highest_relief_m]`. `deep_terrain_params(tectonics, planet)` sets both as a `ColumnPlanet` of those plates has them, so the deep ball is the same planet as the one seen from orbit. With the default planet the sea stands at 0 m on the plates' relief and covers 68% of the surface; with an ocean fraction of 0.8, at 538 m and 80%. The planet's columns are land or sea as the deep ground at their place is in 85% or more of it, as near the coasts they differ.
* **Chunks known without generating them.** `uniform_material` and `classify` (a `ChunkClassifier` for `ChunkSelection`) tell which chunks are all rock, water or air from bounds of the elevation over them that are never too narrow, so most of the chunks under the ground and in the sky are never made. On the Earth, from 2 m over the ground with a 1080-pixel window 60° high, some 2 600 chunks are selected in view, a fifth of them all rock or air after all.
* **Meshing.** `generate` gives a chunk's cells and its halo, the cells around it, to the bit as the chunks there have them, for `build_chunk_mesh`. `material` and `shape` give what one cell of any level holds and its shape, as `generate` would, without the rest of its chunk. With the shapes a chunk of the ground takes some 35% longer to generate and 25% longer to mesh, with 3% fewer triangles.

<p align="center"><img src="../images/hillside.gif" alt="A walk on foot up a hillside of dry grass, the ground sloping under the feet" width="60%"></p>
<p align="center"><sub>Up a hillside, 1.5 m a frame (<code>--record-walk</code>), in the viewer: the ground slopes where it rises a cell or less from one corner to the next, and rises in steps of slopes where it is steeper.</sub></p>

## Edits

<p align="center"><img src="../images/dig.gif" alt="A moat dug all around the eye in a tropical forest: under the jungle floor, its soil, and sandstone at the bottom" width="60%"></p>
<p align="center"><sub>A moat dug all around, a ball 3 m wide a frame where the eye looks (<code>--record-dig</code>), turning 12° a frame, in the viewer: under the jungle floor its 3 m of soil, then rock.</sub></p>

`DeepEdits` keeps what the cells of the ball are set to hold and their shape, only where either differs from the terrain, so an edit back to it leaves nothing. `set` takes the shape, Normal by default, so rock put into a slope of the terrain fills the cell; air and water are always Normal. A cell a level up is Normal where the edits change its children's majority, and as the terrain has it where they do not, so a slope set in one cell is not seen from a level up. After an edit each level over it is worked out from the one under it, by the majority of its children, but only where the edits change that majority: so the levels are exactly the terrain where nothing was edited, one cell dug is not seen from a level up, and a tunnel is seen once it is as wide as the cells. `classifier()` makes `ChunkSelection` descend into the chunks with an edit within, as a tunnel under the ground is in chunks the terrain gives as all rock ([`deep_edits.hpp`](../../include/sphorex/terrain/deep_edits.hpp)).

With a folder, the edits of each chunk are a file of their own: each cell, then what it holds and its shape. A file is read the first time its chunk is asked about and written whole by `save`. Files of the first version, from before shapes, are read with every cell Normal. `ball.info` holds the ball and the terrain they are for, and a folder with edits of another is refused; one without edits is taken for the one asked for.

`WaterFlow` has the water run into what an edit opens ([`water_flow.hpp`](../../include/sphorex/terrain/water_flow.hpp)). Water does not run out: a cell dug beside the sea, a lake or a river, or beside water joined to it, fills, and from it the water goes down, sideways and up again to the level it comes from, never over it, the lowest cells first. Water that was poured, joined to none of the terrain's, only falls and spreads 4 cells over what is solid. One edit lets the sea in 48 cells sideways and into 8 192 cells at most, and another where it stopped lets it go on. It goes round plants, and fills the open part of a slope by giving it its wet shape. The cells it fills are edits as any other.

`cell_bond()` tells whether two cells beside each other are joined, and how ([`cell_bond.hpp`](../../include/sphorex/terrain/cell_bond.hpp)). Nothing is kept for it: it follows from what they hold and from their shapes. Their solids must touch: cells one over the other always do, and those side by side do unless what they fill of the side they share meets in a line at most, as where a slope comes down to it. And their materials must hold on to each other: two firm ones do, as two of leaves (`Bond::Holds`); leaves on something firm only hang from it (`Bond::Hangs`), so a tree cut down does not stay up in the crown of the next.

`CellFall` has fall what an edit leaves with nothing to hold it up ([`cell_fall.hpp`](../../include/sphorex/terrain/cell_fall.hpp)): a cell, a wall, a tree with its leaves. From the cells beside the edit it follows those joined to them, the lowest first; if they lead 64 cells down, to a sea's ice or to more than 8 192 cells, they are held, and if they end before, they fall. With a tree go the leaves nearer to it than to anything firm that stands, up to 12 cells away. They fall straight down, each cell in its own column, so that wherever they stop they are cells of the ball again, with their shapes; they do not turn over. They speed up as gravity has it, slower in water, where wood floats and rock sinks, go through leaves, and stop where a firm cell of theirs would go into another. All of it is of the ball's own cells, whatever level is drawn; the coarser levels take the edits as those of any other. What the terrain makes floating is left as it is until an edit beside it.

## Chunk store

`ChunkStore` generates the chunks wanted on the threads of a `WorkPool`, with the edits in ([`chunk_store.hpp`](../../include/sphorex/terrain/chunk_store.hpp), [`work_pool.hpp`](../../include/sphorex/work_pool.hpp)). `request` is given the chunks wanted, nearest first, in place of those asked for before, and a chunk wanted no more before its turn is not generated; `find` gives a chunk's cells once they are ready, and `take_ready` tells which became ready or changed since it was last asked. They are kept up to `capacity_bytes` (512 MiB), dropping those wanted least recently first; the viewer takes `chunk_capacity_bytes()` ([`memory_limits.hpp`](../../include/sphorex/terrain/memory_limits.hpp)), which is more for cells finer than 0.64 m, up to an eighth of the computer's memory, as `piece_capacity_cells()` is for the trees and stones that a `DeepTerrain` keeps. With `ChunkStoreConfig::meshes` each chunk is meshed too, and an edit has the meshes it touches made again before anything else, those of the chunks across included where it is on their edge. The pool is shared with other work, such as the viewer's clouds, the most urgent first; with `ChunkStoreConfig::background` its threads run at a lower priority than the program's others, so that those of the frames go first.

## Climate

`DeepClimate` ([`deep_climate.hpp`](../../include/sphorex/procgen/deep_climate.hpp)) carries the climate of a planet's models down to any place: the mean temperature of the year and half its swing, the precipitation and the thickness of the ice sheets, as `SphereField`s over the planet's columns, continuous and exactly bounded over any triangle. The temperatures are kept at the sea level and lowered again by the height of the ground at a place (6.5 °C per km by default, `ClimateParams::lapse_rate_k_per_km`), so a peak a kilometre over the columns around it is 6.5 °C colder. `climate_at(dir, elevation_m)` gives a `BiomeClimate`, whose biome follows the rules of `Biomes`. At the land columns of a planet of depth 6, at their own heights, the biome is the column's in 92% of them and the mean temperature is 0.3 °C off: the fields are smoothed over the columns around, so the borders of the biomes run across the columns rather than along their edges.

## The top of the ground

Under the air and the water, the cells are rock but for a skin at the top of the ground, which a `DeepSurface` gives place by place: the topmost cell of ground of each column holds its `top` material and the cells under it hold its `under` one, `under_m` deep, then rock ([whichever is there](#the-rocks)). The top layer is one cell at every level, so the ground keeps its colour as the cells grow coarser; what lies under it shows where the ground is dug or steps down. `DeepMaterial` names them all (soil, sand, grass, dry grass, the floors of the temperate, tropical and cold forests, tundra, snow, ice and silt, after air, water and rock), and they are opaque but water. Without a surface the ground is rock to its top. `BiomeSurface` ([`deep_surface.hpp`](../../include/sphorex/procgen/deep_surface.hpp)) is the surface of a `DeepClimate`: each place takes the layers of the biome of its climate at its height:

| Biome | Top | Under |
|---|---|---|
| ice | ice on the ice sheets, else snow (rock where it is too steep) | ice 4 m, snow 1 m |
| tundra | tundra | soil 0.5 m |
| cold steppe | dry grass | soil 1 m |
| taiga | taiga floor | soil 1 m |
| cold desert | sand | sand 1 m |
| grassland | grass | soil 2 m |
| temperate forest | forest floor | soil 2 m |
| desert | sand | sand 4 m |
| savanna | dry grass | soil 1.5 m |
| tropical forest | jungle floor | soil 3 m |

By the climate alone one biome's ground would end and the next one's begin at one height all along a mountain's side, the tree line as if drawn with a ruler. So near a border (1.5 K to each side, some 230 m up or down a slope; a fifth of the moisture) the ground is of either, by `BiomeSurface::biome_at`: in patches from a kilometre down to some ten metres, each biome over as much of it as its share there, the same shares by which their plants mingle.

By its climate alone the snow would start at one height all around a mountain. So `BiomeSurface::snow_rise_m` moves its start: up to 350 m higher on the slopes that face the sun and as much lower on those that face away, and unevenly from place to place, in waves from 3 km down to 30 m long, so that it comes down in tongues and leaves patches; where that bares the ground, it is as in the tundra. Slopes steeper than some 52° hold no snow, and show their rock. All of this is by the place and the way its ground faces, not by the size of the cells, so the snow's edge stays about where it is from any distance.

Up to 2 m over the sea there are beaches of sand where it thaws; the sea floor is sand down to 40 m and silt deeper. The mesh has no faces between two opaque cells (grass over soil, soil over rock), which nothing would see.

<p align="center">
  <img src="../images/coast-tropical.jpg" alt="A tropical forest under cumulus" width="32%">
  <img src="../images/desert.jpg" alt="A desert of sand with cacti, a few acacias and arches of sandstone" width="32%">
  <img src="../images/snowy-peaks.jpg" alt="Peaks among cumulus, the snow coming down their slopes in tongues" width="32%">
</p>
<p align="center"><sub>The top of the ground from the biomes: a tropical forest, a desert, and the snow of high peaks, uneven at its edge.</sub></p>

## Rivers and lakes

A `DeepWaters` changes the ground of a `DeepTerrain` and puts water over it ([`deep_waters.hpp`](../../include/sphorex/terrain/deep_waters.hpp)); its shapes are `DeepWaterParams`, `deep.waters.*` in the viewer.

* **A river** is a chain of stretches, each a great circle arc with a width, a depth and the level of its water along it. Within half its width the ground is cut to a bed under the level and filled with water. Past the banks lies a flat floodplain, `floodplain_widths` (10) times its width wide, which narrows the more the river falls, to nothing in the mountains, where it runs in a gorge; past the floodplain a valley's walls rise, at `wall_slope` (0.25) at first and steeper further out. A river of 0.5 km across a plain has some 5 km of flat ground on either side, one of 80 m falling 2% runs in a gorge. Where the ground is lower than the water, a levee next to the banks holds it, for at most `levee_m` (30 m); nor does the floodplain of a lower river take away the banks of a higher one that crosses it.
* **A lake** is a set of triangles of the tiling with a level: within them there is water wherever the ground is under it, and around them ground under it is raised to a shore that drops at `shore_slope` (0.08) for up to `shore_m` (1.5 km). A river that ends in a lake comes to it at the lake's level, and has no levees in it.
* **Meanders.** Before a place is compared with the waters it is moved by a smooth noise (`warp()`: 500 m over waves of 6 km, in five octaves), so the arcs wind within the valleys they follow and the lakes' edges wander. It never folds the ground over itself. On top of that each river winds as wide as it is: over some 11 of its widths, up to `meander_widths` (1.8) of them to the sides where it falls gently, a little unevenly, and not at all in a gorge or where another joins it. The bank outside a bend is a step up to the floodplain, the one inside a gentle slope, and the river is wider in some places than in others.
* **Steps.** A cell is water only if it lies wholly under the level, so a river's water falls in steps of a cell. Its bed lies under the top of each step rather than under the level (for cells up to 64 m), so every step is alike: a bed falling evenly under the steps would lie deeper down each one, its shallows by the banks wide at its head and gone at its foot, in curves across the river and teeth of sand along its banks. Each stretch's water is its own, even within a river's width past the end of the one before.
* **From far.** At a coarse level a river narrower than 2.3 cells is that wide and two cells deep, enough for a line of whole columns of water, so it stays as the eye goes away, up to cells of 64 m; its bed is drawn as deep as the river is, though (`ChunkHalo::beds`), so the water is of one colour near and far; with larger ones the narrow rivers are gone. The ground under a river or a lake takes the layers of a sea floor as deep.
* **Banks.** Each place also gets how damp the nearest water keeps it, the same at every level, for [what grows there](biomes.md#over-the-planet).

`deep_waters()` ([`deep_rivers.hpp`](../../include/sphorex/procgen/deep_rivers.hpp)) lays them out from the planet's rivers model, which says how much water every column gives, over the terrain's own ground: the columns are bisected into cells of about `cell_km` (4.5 km), and the water is run again over them, with the same drainage as the model's. Over a ground with valleys (`DeepValleys`) the water runs over their nodes instead, by the way it cut them, so the rivers run along the valleys' floors, and the hollows left in them are the lakes. The hollows are lakes only where the model has lakes; the others are of the noise of the ground, and the water crosses them. The cells whose annual discharge reaches `min_discharge_m3s` (10 m³/s) are rivers, `width_coefficient · Q^0.5` wide and `depth_coefficient · Q^0.4` deep (4 and 0.3: 100 m³/s gives 40 m and 1.9 m, 50 000 m³/s 0.9 km and 23 m; from its source a river's first stretch grows from nothing to that, and its valley with it, so it rises in a point), their levels every `step_m` (500 m) never rising downstream, nor falling more than 8% (0.2% over the floodplain of the river they flow into), so each joins the other at its level, not from over its banks. The lakes are lake cells side by side at one level, of four cells at least. With a cache folder they are laid out once, and read back the same to the bit; given a `ProgressSpan`, it reports how far it has gone and can be cancelled.

On the Earth of the defaults (columns some 290 km across, cells of 4.4 km) that is 3.5 million stretches, 2.8 million km of rivers and 3 400 lakes, laid in some 85 s on 12 threads with 2.5 GB at most, kept in a file of 353 MB and read from it in some 10 s. From 100 m³/s on (`min_discharge_m3s = 100`) they are 1.0 million, 770 000 km, 46 s, 107 MB and 6 s, but the side valleys of the mountains are dry. The rest was measured from 100 m³/s on. The rivers cut 41 m into the ground on average (6 m in the middle of them), rather than 202 m (87 m) without valleys. What follows was measured without valleys too. On the Earth of the defaults the water that reaches the sea is about the model's, 2.06 million m³/s against 2.09, and the largest basin that drains to it is 4.3 million km² rather than the model's 13.7. On the Earth of `grid.depth = 11` more of it reaches the sea than in the model, 1.93 million m³/s against 1.67, the largest basin is 7.1 million km² rather than the model's 21.4, the largest river 92 000 m³/s rather than 210 000, and the ten largest carry 29% of it rather than 63% (the Earth's, some 35 to 40%). The plates are sampled at the middles of the columns, and at 70 km their ridges close into walls that columns of 290 km step over: the model's hollows 50 m deep or more, lakes over their whole columns, cover a fifth of its land rather than a tenth, and its closed basins 29% rather than 17%. Of its 2.20 million m³/s of runoff its lakes that spill lose 0.31 and its closed basins 0.22; the cells, with lakes only in the hollows of their own ground within the model's lakes (13 million km² rather than 35), lose 0.14 and 0.05 of their 2.12. The planet seen from afar keeps the model's rivers, which need not lie where these do; and as the terrain is the plates sampled more finely than the columns, a lake may be dry or reach past the model's.

<p align="center">
  <img src="../images/river.jpg" alt="A river nearly a kilometre wide winding through a tropical forest, seen from 600 m" width="49%">
  <img src="../images/river-valley.jpg" alt="A river winding along the floor of its valley through a forest, with sandy banks" width="49%">
</p>
<p align="center"><sub>A great river of the tropics, nearly a kilometre wide, near its mouth (left), and one some 360 m wide winding along the floor of its valley (right).</sub></p>

## The rocks

Under the skin of the ground, the rock is of the kinds the plates give it (`DeepGeology`, [`deep_geology.hpp`](../../include/sphorex/terrain/deep_geology.hpp); `DeepTerrainParams::geology`, and without it, all of it is plain rock). The crust of a place and the boundary near it make it of one of six provinces, with a cover of strata over a basement:

| Province | Where | Cover | Basement |
|---|---|---|---|
| ocean floor | oceanic plates | shale, limestone | basalt, with gabbro under it |
| volcano | what a hotspot has raised | basalt, tuff | the same |
| volcanic arc | over a plate that sinks under another | andesite, tuff, basalt, shale | andesite, basalt, granite |
| collision range | between two continents | limestone, slate, sandstone, shale, folded | schist, slate, gneiss, marble, peridotite, granite, gabbro |
| rift | where a continent opens | sandstone, basalt, shale, gypsum, rock salt | gneiss, schist, marble, granite, gabbro |
| continental interior | the rest of the continents | sandstone, shale, limestone, gypsum, rock salt | gneiss, schist, marble, granite, gabbro |

The strata are `stratum_m` (14 m) thick on average, from a third of that to nearly twice. Those of the cover lie nearly level, but where continents collide; those of the basement are steep, and plutons of granite and intrusions of gabbro some kilometres wide break them. The contact between both is some depth under the plates' relief: 2.5 km under plains, 700 m under hills, and over the ground in the old massifs, whose basement is bare. Far down is gabbro, and then the peridotite of the mantle. Each plate has strata of its own.

In them there is something to find: seams of coal 1.4 to 3.4 m thick at the foot of some shales, beds of rock salt and gypsum, veins and dykes of quartz and basalt, and bodies of ore 5 to 14 m wide (`ores` times as many; 0: none). They are of what goes with the rock around them:

| In | Ores, the commonest first |
|---|---|
| sandstone | iron, copper, uranium, lead, titanium |
| shale | iron, phosphate, manganese, zinc, copper, cobalt |
| limestone | lead, zinc, bauxite (aluminium), phosphate, iron, manganese |
| marble | graphite, tungsten, zinc, iron, copper |
| granite | quartz, tin, lithium, copper, tungsten, uranium, gold, rare earths |
| slate, schist | quartz, graphite, iron, manganese, zinc, gold, cobalt |
| gneiss | iron, quartz, graphite, uranium, titanium, gold, rare earths |
| andesite | copper, silver, lead, zinc, gold |
| basalt | copper, iron, titanium, zinc, nickel, cobalt |
| tuff | sulfur, silver, lithium, uranium |
| gabbro | nickel, chromite (chromium), titanium, copper, cobalt, platinum |
| peridotite | chromite, nickel, cobalt, platinum |
| rock salt, gypsum | sulfur |

In a rift, a fifth of the bodies out of the lavas are of rare earths. The ores go by districts 3 km wide: a few of those of a rock abound in one, and others in the next, so what is found once is worth looking for around.

All of it is by the place alone, not by the ground over it: a valley cuts through the strata, and its two walls show the same ones. The slopes too steep for snow, the walls of the caves and whatever is dug show them. Cells over 2.5 m thick have no seams nor ores, which are thinner than they are, and those over 32 m are plain rock. No face is drawn between two rocks, so a chunk all under the ground is still known to be "all rock" without making it, whichever they are; one that is made with rock in it takes some 2 ms more on one thread (5.1 ms for 2.7).

## Caves

Under dry ground tunnels wind through the rock (`DeepCaveParams`; `depth_m = 0` leaves none). Three fields of noise are taken in 3D, of `wavelength_m` (80 m): a cell is air where the first two are both within `radius` (0.045) of 0, the line where their zero surfaces meet, and the third, where high, makes it up to `chambers` (2) times wider. Tunnels are some 6 m across, one every 300 m or so along a line, and turn about 1% of the rock under the land into air. They are only in the regions where a field of `region_wavelength_m` (3 km) is over `region_threshold` (0.05), about two fifths of the land, narrowing to nothing at their edges; never under the sea, a river or a lake; from under a roof of `roof_m` (8 m) of rock, which they break only at the entrances (where a field of `entrance_wavelength_m`, 250 m, is over `entrance_threshold`, 0.45), down to `depth_m` (120 m). Only the finest levels, with cells up to 2 m thick, have caves: a tunnel is a few cells wide, and seen from further it is under the ground. `in_cave()` tells whether a point is in one. In the viewer, from over the ground, the chunks wholly under it are asked for after the rest: the caves come once what is seen is there.

## What it costs

On the Earth, from 2 m over the ground with a 1080-pixel window 60° high and 11 threads:

| Cells look at most | Chunks | Ready | Triangles | Held |
|---|---|---|---|---|
| 3 px | 2 558 | 3.4 s | 9.9 M | 298 MiB |
| 6 px | 1 044 | 1.3 s | 4.0 M | 119 MiB |
| 12 px | 559 | 0.6 s | 2.0 M | 60 MiB |

The first update of the selection takes 0.3 s and the next ones 8 ms. A chunk of level 0 takes some 8 ms to generate, and one of level 10 some 3.5 ms. The nearest 10 are meshed in 20 to 30 ms, and digging a cell has its mesh made again in 3 ms.

## In the viewer

`sphorex_viewer` opens a planet of cells of a metre (see [The deep planet](../deep-planet.md)).
