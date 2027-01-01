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
  <img src="../images/savanna.jpg" alt="Acacias on the dry grass of a savanna, with mangroves down to a beach and a shallow sea" width="32%">
  <img src="../images/desert.jpg" alt="A desert of sand with cacti, a few acacias and arches of sandstone" width="32%">
</p>
<p align="center">
  <img src="../images/grassland.jpg" alt="A grassland with groves of cypresses, olives and stone pines under bare hills" width="32%">
  <img src="../images/taiga.jpg" alt="A taiga of spruces, pines, larches and birches" width="32%">
  <img src="../images/tundra.jpg" alt="Tundra on a mountain's slopes, under its snow" width="32%">
</p>
<p align="center"><sub>Warm and wet to cold: tropical forest, savanna and desert (top); grassland, taiga and tundra below the snow (bottom), each as the deep planet draws its ground.</sub></p>

```cpp
Biomes biomes(*shared_planet, world);          // under its SurfaceClimate, with the rivers' evaporation
Biome b = biomes.kind(c);                      // of column c (Biome::Sea under the sea)
double moisture = biomes.climate(c).moisture();
BiomeWeights share = biomes.weights(c);        // blended across the borders, to draw them
```

## What stands on the ground

`piece_cells()` ([`ground_pieces.hpp`](../../include/sphorex/procgen/ground_pieces.hpp)) makes trees, bushes, cacti, stones and blocks of ice of the cells of a `DeepBall`. Each piece is a few solids given by a function of the place; a cell is full with at least six of its eight corners within one (five, in the coarser cells of the distance). The seed turns each piece and draws its size and its lumps, and how the trunks of some trees bend: the palms' lean out from the foot and then rise, the acacias' part low into three, the oaks' are short and crooked under thick boughs, and the pines' are nearly straight, leaning or winding. The olives are thick and twisted for their height, the willows hang down nearly to the ground, the mangroves stand on arching roots, the mountain pines are dwarfed and bent by the wind, the spruces, the larches and the crowns of the sequoias are whorls of boughs round the trunk (`modelling::conifer()`), long and hanging low down and short towards a pointed top, the poplars and the cypresses are columns of plumes of leaves that rise (`modelling::plumes()`), and from the boughs of the birches they hang, the cypresses are dark and pointed, the stone pines parasols on bare trunks, the sequoias the tallest of all, with a narrow crown high on a huge trunk, and the boughs of the dragon trees fan out under a flat dome. The leaves of each species of tree are a material of their own, with its own green: dark in the giant trees, yellowish in the palms and the birches, greyish in the baobabs and the olives. Those of the flowering trees are pink, all in blossom.

All the trees but the tree ferns and the mountain pines have a design for each age (`TreeAge`, `aged_design()`). With cells of 0.9 m an age has to show in the outline, not in the twigs:

| Age | Outline |
|---|---|
| sapling | 3 to 4 m high (less, those of small kinds), in leaf from near the ground; the palms a tuft of fronds on the ground |
| young | half to two thirds as high as a mature one, narrow, on a thin straight trunk; the pines are still pointed cones of boughs |
| mature | the kind's own |
| old | oaks, beeches, birches and pines have a thick trunk and a broad crown in tufts, with a dead bough in a gap; the spruces are bare low down, with fewer boughs under a dry top; the others are as the mature, as large as they get |
| dead | standing, without leaves, broken off, with the stubs of some boughs |
| stump | 1 to 2 m, with moss |

| Biome | Pieces |
|---|---|
| ice | ice blocks, snowy boulders |
| tundra | dwarf shrubs, mossy and snowy boulders, mountain pines |
| cold steppe | dry bushes, standing stones, boulders |
| taiga | spruces, some under snow, pines, larches, birches, mountain pines, dwarf shrubs, fallen logs, mossy boulders |
| cold desert | sandstone spires, standing stones, dry bushes |
| grassland | oaks, poplars, olives, cypresses, stone pines, willows, bushes, wild hedges, boulders |
| temperate forest | sequoias, oaks, beeches, birches, pines, poplars, willows, bushes, wild hedges, fallen logs, mossy boulders |
| desert | sandstone arches and spires, saguaros, barrel cacti, dragon trees, dry bushes |
| savanna | acacias, baobabs, termite mounds, dry bushes, mangroves |
| tropical forest | giant trees with buttresses, jungle trees, banyans, cecropias, flowering trees, palms, tree ferns, mangroves, bushes |

A program can add its own, or change where each grows: see [Trees and stones](../extending.md#trees-and-stones).

### Over the planet

`GroundCover` ([`ground_cover.hpp`](../../include/sphorex/procgen/ground_cover.hpp)) says which stands where, and a `DeepTerrain` made with it (its `DeepCover`) grows them over its ground, chunk by chunk, with nothing kept but the last ones grown:

* **By place.** The sphere is parted into quads of some 38 m², each with one small piece at most, somewhere in it, and into others 16 times as large for the great ones (giant trees, sequoias, baobabs, arches, spires…), which keep the small ones off.
* **By seed and biome.** A draw picks a kind, or none, by how often each stands in the biome there; near a border, of both by their shares. A field of noise opens clearings in the woods and gathers the oaks of the grassland and most acacias in groves. The colder the taiga, the more of its spruces are under snow, and so are the boulders of the tundra.
* **By stands.** The species of a wood keep together: each has a field of noise some 260 m long, and where its own is high it takes the places of the others, as many trees in all. Here there are more pines, there more beeches. No size is drawn: what sets two of a kind apart is their age and the way they are turned.
* **By age.** Of the trees that have ages, about half are mature. At the edges of a wood more are young (`ages_at()`: half of them saplings or young, a tenth old, dead or stumps); within, where they have stood for longer, more are old and dead (a fifth and a quarter). More saplings come up among the bushes of the clearings, and around the groves of the grassland. From afar the crowns are of the same mixture, each age by the ground it covers.
* **By thickets.** Besides the bushes scattered about, others grow close together in patches some tens of metres wide, by a field of noise of their own: in the forests in the clearings and at the edges, with few under the trees; in open lands anywhere, but twice as close around the groves and along the banks. In all there are some 25 to 50 bushes a hectare, but in the ice and the deserts, which have fewer.
* **By rows.** Wild hedges, bushes grown together some 10 m long, stand in the grassland and the temperate forest along the lines where another field of noise is 0. They wind over some 170 m, each hedge turned to its line, and break off here and there.
* **By moisture.** Within a biome the plants stand closer the more it rains for what may evaporate: a savanna has a third of its trees next to the desert and 1.7 times as many next to the rain forest, a grassland from 0.3 to 1.8 times, the forests from some 0.6 to 1.2. The stones stay as they are.
* **By the rivers and the lakes.** Their water keeps the ground damp (`DeepWaters::Shape::damp`): all of it by the water, less and less up to 300 m from it, and none 15 m over its level. There the plants have as much as 0.5 more moisture, so those of a wetter biome grow, with few clearings: strips of jungle through the savanna, of oaks through the grassland, of acacias through the desert. The strips are uneven, by noise some 700, 170 and 45 m long and from a tree to the next: wide here, narrow or broken off there, with the kinds of both biomes mingled. The ground under them keeps its own top.
* **By relief.** Water runs off the crests into the hollows, and the sun dries the slopes it faces (`CoverLie`, `GroundCover::wetness_of()`). How high a place stands over the ground 500 m around it gives it up to some 40 % more moisture in the valleys and as much less on the crests, and a slope towards the equator or away from it up to some 25 % less or more. So the woods are closer and the groves larger in the valleys and on the shady sides, and near a biome's border the plants of the wetter one come up the hollows.
* **By site.** Some kinds keep to a place of their own, where they take over from others: willows along the rivers and lakes of the grassland and the temperate forest, mangroves on the lowest ground by warm seas, down to half a metre over them, and mountain pines over some 250 m near the tree line, between the taiga and the tundra. Olives, cypresses and stone pines stand in groves where the grassland is warm, and sequoias in the hearts of the temperate woods, away from their edges.
* **By slope and water.** Nothing but mangroves stands on the beach, and nothing where the ground around is under a river, a lake or the sea, nor over the mouth of a cave; great stones and logs need ground under 35 %, hedges under 45 %, giant trees, sequoias and baobabs under 50 %, acacias, palms, willows and mangroves under 70 %, the other broad-leaved trees under 85 %, stones under 90 %, spruces, pines, larches and birches under 95 %, bushes and mountain pines under 120 %. The plants do not end at that slope at once: they thin out from half of it.
* **By level.** With cells up to 4 m thick each piece stands in the same place at every level, made of that level's cells, and is lost when it is smaller than they are, as the saplings are in those of 4 m. With cells up to 15 m, larger than most trees, the woods are a canopy: crowns at the corners of the cells, over the same share of the ground. The relief counts at every level up to cells of 64 m. From farther, they are the colour of the ground, cell by cell that of one of the species there, each as often as it covers the ground.

<p align="center"><img src="../images/river-woods.jpg" alt="A strip of jungle along both banks of a river that winds through a savanna of scattered acacias" width="60%"></p>
<p align="center"><sub>A river some 60 m wide through a savanna: jungle where its water reaches, scattered acacias past it.</sub></p>

* **From models.** Each kind has one model of each age, with its leaves and, if it sheds them, without; what has no ages (bushes, stones, tree ferns…) has eight. Where the cells are under 0.4 m a tree is not worked out: it is its model's cells, turned and copied over the columns of the ball, at every level from the same model, in runs of cells over each other. In larger ones, where a trunk is a single cell and would break off between two grids that do not match, its cells come from its solids, modelled once too. `GroundCover::prepare()` makes the models at the start, on all the threads, and keeps them with the valleys and the rivers in the cache, for any planet of cells as large: with cells of 8 cm, 5 s and 38 MB, and then 0.1 s. An oak of those cells takes some 4 ms rather than 340. Those of a program's own are made at each start.

`deep.cover` sets how many there are, over what the biomes have (1; 0: none). As the rest of the terrain, they can be dug, and edits made over one cover are not for another.

It takes work: flying over the tropical forest at 15 m/s on 12 threads and a GeForce RTX 3060 Laptop, with cells of 0.9 m a chunk takes some 21 ms rather than 10 without trees, with the threads working 7 % of the time; with cells of 8 cm, 8 ms, the threads working half of the time, and some 1 % of the window is still to come.

### Walks

Some 40 m on foot through each biome, as the deep planet draws it:

<p align="center">
  <img src="../images/walk-tropical-forest.gif" alt="A walk between the tall trunks of a tropical forest, pink crowns among the green" width="32%">
  <img src="../images/walk-savanna.gif" alt="A walk up the dry grass of a savanna towards a baobab" width="32%">
  <img src="../images/walk-desert.gif" alt="A walk over the sand of a desert, past a cactus and pillars of sandstone" width="32%">
</p>
<p align="center">
  <img src="../images/walk-temperate-forest.gif" alt="A walk under the broad crowns of a temperate forest" width="32%">
  <img src="../images/walk-grassland.gif" alt="A walk over a grassland among cypresses, oaks and stone pines" width="32%">
  <img src="../images/walk-cold-desert.gif" alt="A walk over the sand of a cold desert, cacti on the rise ahead" width="32%">
</p>
<p align="center">
  <img src="../images/walk-taiga.gif" alt="A walk among the spruces, pines and larches of a taiga" width="32%">
  <img src="../images/walk-tundra.gif" alt="A walk over a tundra past boulders with moss, a bare peak behind" width="32%">
  <img src="../images/walk-ice.gif" alt="A walk over the snow past blocks of blue ice" width="32%">
</p>
<p align="center"><sub>By rows, each from wet to dry but the last: tropical forest, savanna, desert (warm); temperate forest, grassland, cold desert (temperate); taiga, tundra, ice (cold). The cold steppe is missing: this planet has hardly any.</sub></p>

### Samples

In the viewer, `--samples biome` sets two of each kind of a biome (`tropical-forest`, `cold-desert`…, or `here` for the one under the eye) ahead of where the eye starts, as edits of the cells, on ground without a cover, so they can be walked around, dug, and kept with `--deep-edits`; a terrain made again from the panel loses them.

<p align="center"><img src="../images/samples.jpg" alt="Ten views of the pieces of each biome: from giant tropical trees to blocks of ice" width="100%"></p>
<p align="center"><sub>From the top left, by rows: tropical forest, savanna; desert, cold desert; grassland, temperate forest; taiga, cold steppe (on a savanna's dry grass, as this planet has hardly any); tundra, ice.</sub></p>

```cpp
for (const PieceCell& p : piece_cells(ball, PieceKind::Oak, foot, seed)) {  // foot: a point on the ground
    if (edits.contents(ball.cell_of(p.id)) == air) edits.set(p.id, std::uint8_t(p.material), p.shape);
}
```
