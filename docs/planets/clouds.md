# Clouds

Part of the [Sphorex reference](../REFERENCE.md).

The clouds come in twice. The climate solves its temperatures under the cover its water cycle makes, so the clouds change the climate. And `CloudField` draws the single clouds inside the climate's cells, of ten genera, drifting with the wind, at any direction and time, from the planet's seed. Their parameters are `clouds.*` in `PlanetConfig` ([`cloud_params.hpp`](../../include/sphorex/clouds/cloud_params.hpp)); how each part works is in [`clouds.hpp`](../../include/sphorex/clouds/clouds.hpp), [`cloud_genera.hpp`](../../include/sphorex/clouds/cloud_genera.hpp) and [`cloudy_climate.hpp`](../../include/sphorex/clouds/cloudy_climate.hpp).

## Clouds in the climate

Clouds shade the surface and hold its infrared back. `ClimateMap` takes a cloud cover per cell and snapshot (`ClimateInputs::cloud_cover`): the more cover, the less starlight a cell absorbs (`climate.cloud_albedo`) and the less infrared it emits (`climate.cloud_greenhouse_wm2`). The albedos and `climate.olr_a_wm2` were calibrated with the average clouds already in them, so the effects are counted from a reference cover (`ClimateParams::cloud_reference_cover`): a planet with that cover everywhere has the same climate as one without a cover. A full deck cools (the shade beats the greenhouse, as on Earth), a clear sky warms, and clouds damp the seasons over land.

`solve_cloudy_climate()` solves them together: the climate, its clouds, then the climate again under those clouds and driven by their model's winds, `precip.feedback_passes` times (0: the clouds do not change the temperatures, and the sea's currents follow the pressure belts' winds). Going on from a previous solution starts under its clouds and needs no extra pass, which is what each glacial step and each move of the sea in the viewer do.

With the defaults:

* the overcast storm tracks are 1–2 K cooler, the clear subtropics about a kelvin warmer, and the thermal equator, under cumulus that shade less than the mean deck, about a kelvin warmer;
* the seasons of high-latitude land are milder;
* the global mean hardly changes, at about 14 °C;
* a colder planet has less vapour and fewer clouds, so more sunlight: the clouds damp ice ages a little.

`cloud_shade_wm2()` and `cloud_greenhouse_wm2()` give their global effect against the reference cover.

<p align="center"><img src="../images/map-clouds.jpg" alt="The cloud cover of the climate over the planet seen from orbit" width="40%"></p>
<p align="center"><sub>The cloud cover the climate is solved under: overcast storm tracks and tropics, clearer subtropics.</sub></p>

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

## The cloud field

```cpp
CloudField clouds(world, CloudParams{}, seed);       // of a SurfaceClimate
CloudField::Probe at = clouds.probe(direction);      // precompute for points sampled often
CloudField::Frame now = clouds.frame(t_days);        // the model's state at time t
double cover = clouds.sample(at, now).cover;         // 0 = clear .. 1 = overcast
```

The same seed gives the same clouds at the same time.

<p align="center"><img src="../images/deep-orbit.jpg" alt="The planet from orbit under the clouds of its cloud field" width="40%"></p>
<p align="center"><sub>The cloud field from orbit: the model's cover cut into cloud systems and single clouds.</sub></p>

### The pattern

The model's cells are hundreds of kilometres across. `CloudField` cuts seeded fractal noise (`clouds.scale_km`, `clouds.octaves`) at the threshold that leaves exactly the model's cover above it, with soft edges (`clouds.softness`), so the clouds hide the share of the sky the model says. The model's fields are interpolated between the vertices of its mesh, so the clouds have no seams between its cells.

* **Drift.** The pattern drifts with the wind at the middle of the clouds' height, so tall clouds outrun low ones. Whole cloud masses travel at the wind's speed, about 900 km a day on average (some 600 in the tropics and 1 000–1 300, eastwards, in the mid-latitudes with the Earth's orbit), and still lie on average where the model has them.
* **Life.** Every `clouds.lifetime_hours` a new pattern forms while the old one dissolves, so the clouds change without jumping. With 240 hours the clouds' air keeps them: a box 220 km across that follows the wind keeps its cloud cover with a correlation of about 0.9 after 6 hours and 0.4–0.7 after a day (more in the tropics, less where the storms wind the clouds up), as cloud systems last a day or a few on the Earth. Over a fixed place they change faster, as the wind carries them by: about 0.8 after 6 hours in the tropics and the subtropics, 0.6 in the mid-latitudes.
* **Single clouds.** The systems of the pattern break into single clouds about `clouds.cloud_km` across (0 keeps the systems whole). Heaps and ripples always leave gaps between them, even where they fill the sky, while the sheets (stratus, nimbostratus, altostratus, cirrostratus) only open where they are thinning. Each rises from its edge to its core, a dome, and has its own base, up to `clouds.base_relief_km` higher or lower than its neighbours', so that the bases of the low clouds are not one ceiling.

### Storms

The model only has the season's mean winds, so the travelling lows of the mid-latitudes are added here: up to `clouds.storms` in each hemisphere, born where the westerly shear is strongest, carried by the wind for `clouds.storm_days` while they grow and fade. Their winds (`clouds.storm_wind_ms` at `clouds.storm_radius_km`) wind the clouds into spirals, anticlockwise in the north, with more clouds ahead of them and clearer skies behind.

They also change the weather of the moment (`weather(t_days, weather_days)`): it rains harder under their clouds and less around and behind them, so that the planet's total stays the model's at every moment, and their winds bring warm air ahead of them and cold air behind (`clouds.storm_air_hours`; up to some 12 K, zero on average). The climate does not see any of this: its mean rain already has the storm tracks, and the rivers, the snow and the ice follow it. Over a year the storms change the rain of a place by 5–10% and its temperature by half a kelvin at most.

### Heights

What follows from the air of a point alone, its base, depth, top, genus and rain, is `CloudGenera`'s, which keeps no state.

* **Base.** The base is the lifting condensation level of the air near the ground. The open sea and wet soil keep that air about 80% damp whatever the dry air above them, while over dry land and sea ice it is as dry as the column. So the clouds of the seas and of wet land are low, stratocumulus and cumulus some 1.5 km up, and those of the deserts high; all lie `clouds.lowest_base_km` higher. It is measured over the mean height of the ground around, not over each slope, so the clouds are level across a mountain range, and its peaks reach into the low ones or stand above them.
* **Depth.** The depth holds the cloud's water at `clouds.water_content_g_m3`, so the wet clouds that rain tower over thin ones. Within a cloud it grows from its edges to its cores, which gives overcast skies a relief that drifts too; the cores' bases lie lower (`clouds.base_relief_km`). It is bent towards the typical depth of the cloud's genus, so the layers are thin and only the storms tower.
* **Top.** A tower stops where its air is no warmer than the air around: the deepest at `clouds.tropopause_km`, the thinner lower, their tops bending over towards it, so the storms do not all end at one flat ceiling.

With the defaults the bases lie mostly 1.5–5 km above the sea and the tops 2–12 km. How many clouds there are does not depend on any of this: that is the model's cover, from its cloud water.

### Genera

Each cloud is one of ten genera (`CloudGenus`), from its height, its depth, the share of the sky its air covers, its rain and how unstable its air is. Warm air, rising air and the cold air behind a storm are unstable and make heaps; cool air, sinking air and the warm air ahead of a storm are stable and make layers.

| Genus | Kind | Where | Typical depth |
|---|---|---|---|
| cumulus | heap, low | unstable air | 1.5 km |
| cumulonimbus | heap, deep | unstable air that is deep and rains hard | 10 km |
| stratus | layer, low | stable air covering the sky, with a low base | 0.5 km |
| stratocumulus | layer, low, broken | stable air | 0.8 km |
| nimbostratus | layer, deep | stable air that is deep and rains | 3.5 km |
| altostratus | layer, middle | bases over 2.5 km over the ground, covering most of the sky | 2 km |
| altocumulus | layer, middle, broken | bases over 2.5 km, broken | 0.8 km |
| cirrostratus | ice, sheet | bases over 4.5 km, or thin clouds colder than −25 °C, covering most of the sky | 1 km |
| cirrocumulus | ice, broken | the same, in unstable air | 0.5 km |
| cirrus | ice | the same, otherwise | 1 km |

So the tropics fill with cumulus and cumulonimbus, the subtropical highs and the cold seas with stratocumulus and stratus, the storm tracks with nimbostratus, and the polar air with stratus and thin cirrus.

<p align="center">
  <img src="../images/cumulus.gif" alt="Cumulus growing, drifting and dissolving over a tropical forest" width="49%">
  <img src="../images/altocumulus.jpg" alt="A desert with arches of sandstone under altocumulus" width="49%">
</p>
<p align="center"><sub>Cumulus of a tropical morning, three minutes a frame (left), and altocumulus over a desert, where the dry air keeps the bases high (right).</sub></p>

### High clouds

Over all of them a second, thin layer of ice clouds may lie, with a finer pattern of its own, drifting with the clouds under it. It covers its own share of the sky:

* sheets of ice ahead of the storms, in the warm air they bring: the warm fronts' cirrus and cirrostratus, up to 85% of the sky;
* the ice the storms lift slowly over their tracks, where their mean ascent beats the season's mean sinking: the cirrus of the mid-latitudes' jet streams, up to 35%;
* the anvils that spread from the tops of the storms of warm, unstable, rainy air, up to 80%;
* some thin cirrus wherever the air is damp, up to 25%.

Its base is where the air is colder than −25 °C: some 8 km above the sea in the tropics and 5–7 km near the poles. It is `clouds.high_depth_km` deep at its mean (0: no high clouds), deeper in the anvils, and lies over the other cloud of its column and under the tropopause.

With the defaults its air covers about a third of the sky and its drawn clouds a fifth, as the Earth's high clouds do: some 45% of the sky near the equator, 20–30% in the mid-latitudes' storm tracks, some 6% over the subtropical highs and 10–15% near the poles. They are mostly cirrus, with the cirrostratus of the anvils in the tropics and of the warm fronts in the mid-latitudes.

### The genera in the climate

The genera feed back on the climate: each shades the surface and holds its infrared back in its own way (`radiation(genus)`, against the climate's mean deck). The low layers, whose tops are nearly as warm as the ground, send much starlight back and hold little infrared; thin, cold ice lets the starlight through and holds much infrared; towers do both. `solve_cloudy_climate` gives the climate the genera of the mean air of each cell on every pass, without drawing any clouds, blended with its plain cover by `clouds.genus_feedback` (0: the cover alone). So `clouds.lowest_base_km`, `water_content_g_m3`, `cloud_km`, `high_depth_km` and `genus_feedback` change the climate, and the other cloud parameters only their looks. On Earth-like planets the global mean temperature moves by under a kelvin, while the cells under stratocumulus and stratus cool by up to 2 K and those under cirrus warm by as much.

### Rain

The model's rain is a smooth mean over its cells, dry sky included. `local_rain_mm_day(sample)` gathers it in the cores of the clouds, so that it rains in showers while the mean stays close to the model's. Rain is shown falling where there is at least `clouds.rain_from_mm_day` of it. This is only how the rain looks: the climate, the rivers and the ice follow the model's.

<p align="center"><img src="../images/storm.gif" alt="A morning in the tropics: cumulonimbus towering over the forest, then rain falling from under them" width="60%"></p>
<p align="center"><sub>A morning over a tropical forest, ten minutes a frame from 07:00: the cumulonimbus tower and darken the sky, and from some 09:00 they rain in showers as they pass over, in the viewer.</sub></p>
