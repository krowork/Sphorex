# Biomes

Part of the [Sphorex reference](../REFERENCE.md).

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
