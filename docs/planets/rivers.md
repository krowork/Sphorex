# Rivers

Part of the [Sphorex reference](../REFERENCE.md).

`Rivers` runs the rain and the mountains' snow down to the sea on the planet's own columns, much finer than the climate mesh. Each land column gets the precipitation and surface temperature of each season (the lapse rate makes mountains colder): below `precip.snow_temperature_c` the precipitation piles up as a snowpack that melts at `precip.melt_mm_per_degree_day` (`SnowParams`, by default those of the climate's precipitation; the melt changes the rivers and the ice sheets, not the climate), so mountain rivers swell in spring and summer; snow that never melts feeds them as glaciers would. Part of the water evaporates, by Fu's Budyko curve with a potential evaporation that grows with the temperature (`rivers.pet_mm_per_day_per_k`, `rivers.budyko_omega`); of the rest, `rivers.baseflow_share` seeps through the ground and flows all year. A priority flood from the sea gives every column a way down, over the lowest rim of any depression. Depressions deeper than `rivers.lake_min_depth_m` are lakes, which evaporate `rivers.lake_evaporation_scale` times the potential: a lake that loses more than it gets does not spill, and covers only the lowest part of its closed basin; the rest is a dry lake bed. Columns that carry a minimum discharge from a basin wide enough are rivers, with a Strahler order. The minimum discharge follows the area of a column, which halves with each depth `n`: `rivers.river_min_discharge_m3s` at `n` = 12, doubled for each level coarser and halved for each level finer (`rivers.min_discharge_m3s()`), so coarse grids show only the great rivers and fine ones add their tributaries. The width tells valleys from smooth slopes, where the water runs down in parallel strips that would turn the whole slope into rivers: a river starts where its basin's columns, over the length of its longest course, reach `rivers.river_min_basin_width` (about 1 in a strip, several where tributaries meet; `rivers.basin_width(c)`), and goes on downstream from there. With the defaults about four fifths of the land drains to the sea, which gets about two million m³/s (the Earth's, some 1.2 million: a third of the default planet's land is in the wet tropics).

<p align="center"><img src="../images/river.jpg" alt="A river nearly a kilometre wide winding through a tropical forest, seen from 600 m" width="60%"></p>
<p align="center"><sub>One of the widest rivers of the default planet, near its mouth, as the deep planet lays it (see <a href="terrain.md#rivers-and-lakes">Rivers and lakes</a>).</sub></p>

```cpp
Rivers rivers(shared_planet, world, RiverParams{});  // under its SurfaceClimate
double q = rivers.discharge_m3s(c);                  // annual mean leaving column c
double spring = rivers.discharge_at(t_days, c);      // at time t
std::uint32_t down = rivers.receiver(c);             // column the water flows to
WaterKind what = rivers.kind(c);                     // sea, land, river, lake or dry lake bed
```
