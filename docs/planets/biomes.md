# Biomes

Part of the [Sphorex reference](../REFERENCE.md).

`Biomes` gives each land column one biome from its climate over the year, in the manner of Whittaker's diagram. Ground that never thaws, or under an ice sheet, is ice; where the warmest time of the year stays under 10 °C no tree grows and it is tundra. The rest is cold, temperate or warm by its mean temperature (borders at 4 and 18 °C), and dry or wet by its moisture: the precipitation over the potential evaporation, which grows with the temperature as that of the rivers does (`rivers.pet_mm_per_day_per_k`, so it changes both), so the rain that keeps a forest in a cool land leaves a hot one dry. The temperatures are those of the surface, so mountains have belts of biomes as they rise. Rates are per day, so the biomes mean the same with years of any length; the seasons of the rain do not count.

| | dry | between | wet |
|---|---|---|---|
| warm | desert | savanna | tropical forest |
| temperate | cold desert | grassland | temperate forest |
| cold | cold steppe | taiga | taiga |

<p align="center">
  <img src="../images/coast-tropical.jpg" alt="A tropical forest under cumulus" width="32%">
  <img src="../images/savanna.jpg" alt="Acacias and baobabs on the dry grass of a savanna, down to a shallow lake" width="32%">
  <img src="../images/desert.jpg" alt="A desert of sand with cacti, a few acacias and arches of sandstone" width="32%">
</p>
<p align="center">
  <img src="../images/grassland.jpg" alt="A grassland of gentle slopes under a clear sky" width="32%">
  <img src="../images/taiga.jpg" alt="The dark floor of a taiga under cumulus" width="32%">
  <img src="../images/tundra.jpg" alt="Tundra hills under snow" width="32%">
</p>
<p align="center"><sub>Warm and wet to cold: tropical forest, savanna and desert (top); grassland, taiga and tundra under snow (bottom), each as the deep planet draws its ground.</sub></p>

```cpp
Biomes biomes(*shared_planet, world);          // under its SurfaceClimate, with the rivers' evaporation
Biome b = biomes.kind(c);                      // of column c (Biome::Sea under the sea)
double moisture = biomes.climate(c).moisture();
BiomeWeights share = biomes.weights(c);        // blended across the borders, to draw them
```

## What stands on the ground

`piece_cells()` ([`ground_pieces.hpp`](../../include/sphorex/procgen/ground_pieces.hpp)) makes trees, bushes, cacti, stones and blocks of ice of the cells of a `DeepBall` and their [shapes](../grid.md#geometry). Each piece is a few solids given by a function of the place; a cell takes the shape between the corners of the grid that lie within one, so the slopes of neighbours meet, and the triangles round a corner make cones where cubes would make steps. The seed turns each piece and draws its size and its lumps.

| Biome | Pieces |
|---|---|
| ice | ice blocks, snowy boulders |
| tundra | dwarf shrubs, mossy and snowy boulders |
| cold steppe | dry bushes, standing stones, boulders |
| taiga | spruces, some under snow, fallen logs, mossy boulders |
| cold desert | sandstone spires, standing stones, dry bushes |
| grassland | oaks, bushes, boulders |
| temperate forest | oaks, birches, bushes, fallen logs, mossy boulders |
| desert | sandstone arches and spires, saguaros, barrel cacti |
| savanna | acacias, baobabs, termite mounds, dry bushes |
| tropical forest | giant trees with buttresses, jungle trees, palms, bushes |

### Over the planet

`GroundCover` ([`ground_cover.hpp`](../../include/sphorex/procgen/ground_cover.hpp)) says which stands where, and a `DeepTerrain` made with it (its `DeepCover`) grows them over its ground, chunk by chunk, with nothing kept but the last ones grown:

* **By place.** The sphere is parted into triangles of some 38 m², each with one small piece at most, somewhere in it, and into others 16 times as large for the great ones (giant trees, baobabs, arches, spires…), which keep the small ones off.
* **By seed and biome.** A draw picks a kind, or none, by how often each stands in the biome there; near a border, of both by their shares. A field of noise opens clearings in the woods and gathers the oaks of the grassland and most acacias in groves. The colder the taiga, the more of its spruces are under snow, and so are the boulders of the tundra.
* **By slope and water.** Nothing stands on the beach, where the ground around is under a river, a lake or the sea, nor over the mouth of a cave; great pieces and logs need ground under 35 %, trees under 60 %, bushes and stones under 90 %.
* **By level.** With cells up to 4 m thick each piece stands in the same place at every level, made of that level's cells, and is lost when it is smaller than they are. With cells up to 15 m, larger than most trees, the woods are a canopy: crowns at the corners of the cells, over the same share of the ground. From farther, they are the colour of the ground.

`deep.cover` sets how many there are, over what the biomes have (1; 0: none). As the rest of the terrain, they can be dug, and edits made over one cover are not for another.

It takes work: flying over the tropical forest on 12 threads and a GeForce RTX 3060 Laptop, a chunk takes some 11 ms rather than 4 at 10 m/s, and some 130 frames a second are drawn rather than 180; at 150 m/s 19 ms rather than 5 (the threads working 82 % of the time rather than 15), 108 frames rather than 171, and 1 % of the window is still to come.

### Samples

In the viewer, `--samples biome` sets two of each kind of a biome (`tropical-forest`, `cold-desert`…, or `here` for the one under the eye) ahead of where the eye starts, as edits of the cells, on ground without a cover, so they can be walked around, dug, and kept with `--deep-edits`; a terrain made again from the panel loses them.

<p align="center"><img src="../images/samples.jpg" alt="Ten views of the pieces of each biome: from giant tropical trees to blocks of ice" width="100%"></p>
<p align="center"><sub>From the top left, by rows: tropical forest, savanna; desert, cold desert; grassland, temperate forest; taiga, cold steppe (on a savanna's dry grass, as this planet has hardly any); tundra, ice.</sub></p>

```cpp
for (const PieceCell& p : piece_cells(ball, PieceKind::Oak, foot, seed)) {  // foot: a point on the ground
    if (edits.contents(ball.cell_of(p.id)) == air) edits.set(p.id, std::uint8_t(p.material), p.shape);
}
```
