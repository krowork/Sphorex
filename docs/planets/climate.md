# Climate

Part of the [Sphorex reference](../REFERENCE.md).

The climate is an energy balance through the year: first in latitude bands over an all-ocean planet (`ZonalClimate`), then on the planet itself, with its land, seas, sea ice and currents (`ClimateMap`), and with the winds, vapour, clouds and rain that the temperatures give (`Precipitation`). Their parameters are `climate.*` and `precip.*` in `PlanetConfig`, each with its default and what it does in [`climate.hpp`](../../include/sphorex/climate/climate.hpp) and [`precipitation.hpp`](../../include/sphorex/climate/precipitation.hpp); the equations are in the headers.

## Zonal climate

`ZonalClimate` is a seasonal one-dimensional energy balance model (Budyko–Sellers / North) driven by `daily_mean_irradiance`. Each latitude band warms with the starlight it absorbs, cools by emitting infrared (`A + B·T`; a lower `climate.olr_a_wm2` is a stronger greenhouse), stores heat in a mixed ocean layer (`climate.mixed_layer_depth_m`, which damps the seasons) and exchanges heat with its neighbours (`climate.diffusion_wm2k`).

Below `climate.ice_temperature_c` a band is covered by ice, whose higher albedo cools it further. This ice–albedo feedback makes the caps grow in winter and shrink in summer, and allows more than one stable climate for the same star, a partly frozen planet or a snowball, chosen by `climate.initial_temperature_c`.

<p align="center"><img src="../images/map-year.gif" alt="The temperature over the planet through a year: the cold follows the winter from one hemisphere to the other" width="40%"></p>
<p align="center"><sub>The temperature through a year, a fortnight a frame: the cold follows the winter from one hemisphere to the other.</sub></p>

The model is run until one year repeats the previous one; the seasonal cycle is kept as `climate.steps_per_year` snapshots. `temperature(t, latitude)` reads it, `surface_temperature(t, latitude, height_km)` applies a lapse rate above the sea, and `ice_area(t)`, `permanent_ice_area()` and the per-band annual mean, minimum, maximum and ice season summarise it.

The defaults are tuned for `ClimateMap`, whose sea ice must melt before the sea warms. Without it the zonal model is milder: about 16 °C with Earth's orbit, and no ice that lasts the year. With `climate.albedo_ice = 0.65` and `climate.olr_a_wm2 = 207` it gives about 13 °C and frozen poles. A tilt above about 54° gives the poles more starlight over the year than the equator, and they end up warmer.

```cpp
#include <sphorex/climate.hpp>
using namespace sphorex::climate;

ZonalClimate climate(star, ClimateParams{});
double t = climate.temperature(200.0, 0.8);        // °C on day 200 at 46° N
double caps = climate.ice_area(200.0);             // share of the surface under ice
```

## Land and sea

`ClimateMap` solves the same model on the planet itself, on a coarse Sphorex mesh whose cells exchange heat with those around them (across their edges and, where they are not square, over their corners, so that it spreads as fast in every direction) ([`climate_map.hpp`](../../include/sphorex/climate/climate_map.hpp)). The mesh is the surface cells at `climate.grid_depth`: 3 072 cells by default, some 290 km across on the Earth.

**Land and sea in each cell.** Each cell mixes land and sea in the proportion of the planet's dry and flooded columns. What matters most is where the absorbed starlight goes: the sea stores it in its mixed layer and gives it back in winter, while land stores very little (`climate.land_heat_capacity_m`, in metres of water). So continental interiors have strong seasons and the sea mild ones. Open sea and bare land have their own albedo (`climate.albedo_ocean`, `climate.albedo_land`, seen from space, clouds included).

<p align="center"><img src="../images/map-temperature.jpg" alt="The air's temperature near the ground over the planet seen from orbit, from cold blue to warm red" width="40%"></p>
<p align="center"><sub>The temperature near the ground on the first day of the year, in the northern winter: cold towards the north pole, warm in the southern summer.</sub></p>

**Heat between the cells.** The diffusion between the cells carries heat from warm latitudes to cold ones, but as strong as that needs, it would also even a continent out against the seas around it. So it acts on the zonal means in full, and on the departures from them only by `climate.anomaly_diffusion` (0.3). With Earth's orbit, land then swings by 19–30 K over the year at 30–50°, the sea by 3–5, and summer land is 9 K warmer than its sea there, as on the Earth.

**Reading it.** Every column of the planet reads the mesh: `temperature(t, column)` interpolates between the cells' vertices, of their land for a land column and of their sea for a sea one, so there are no seams between the cells; `surface_temperature(t, column)` applies the lapse rate over its height, and `column_year(column)` gives its annual mean, range and ice season.

Every term conserves energy, so the periodic state balances absorbed and emitted energy exactly. With no land, without the ice–albedo feedback and with `anomaly_diffusion` 1, it reproduces `ZonalClimate` within about a degree; with the feedback, the ice edge depends on the resolution. Changing the sea level changes the land, so the climate must be solved again; passing the previous climate as a warm start makes that much faster.

```cpp
ClimateMap map(planet, star, ClimateParams{});
double t = map.surface_temperature(200.0, column);  // °C on day 200 in a column of the planet
ClimateMap::ColumnYear y = map.column_year(column); // annual mean, min, max, ice season
```

## Sea ice

The sea of each cell keeps an enthalpy rather than a temperature (Wagner & Eisenman, 2015): above zero it is open water warmer than its freezing point (`climate.sea_freezing_c`), below zero it is sea ice, whose thickness is the latent heat it would take to melt it. So ice grows through the winter and must melt in spring before the water can warm: it lags the seasons and damps them.

* **It insulates** the water below (`climate.sea_ice_conductivity_wmk`): the surface of thick ice gets much colder than the sea under it, so winters over the ice are harsh. Thin ice is broken by leads of open water and insulates less (`climate.thin_ice_m`).
* **It brightens** the sea as it thickens (`climate.sea_ice_albedo_thickness_m`).
* **It stops growing** at `climate.sea_ice_max_m`: past that, the deep ocean supplies the heat its base loses (`deep_ocean_wm2()`), instead of the centuries it would take to thicken further.
* **The ocean warms it from below** by `climate.ocean_ice_flux_wm2`: the warmer water that currents and upwelling carry under the ice (some 2–5 W/m² under the Arctic's ice, tens under the Southern Ocean's). It keeps the ice of open seas seasonal.

`sea_ice_thickness(t, column)` and `ice(t, column)` (sea ice, snow and ice sheets) read it per column.

The defaults, a mixed layer of 75 m (as deep as the winter mixing of the mid-latitude seas) and 10 W/m² under the ice, give Earth-like seas:

| | The default planet | The Earth |
|---|---|---|
| Summer to winter at 45°, at sea | some 6 K | |
| Sea ice | about a metre thick in winter, reaching 55–60°, melting back every summer, as the Southern Ocean's does | |
| Share of the planet under sea ice | 6–8% on average | about 5% |
| Global mean temperature | about 14 °C | |

An open polar sea keeps no ice through the summer; the Arctic, closed in by land and with less heat under its ice, keeps some. Landmasses that stand high above the sea are cold, snowy plateaus: the planet's hypsometry matters as much as its orbit.

## Currents

The seas have currents (`ocean_current(cell)`, m/s), driven by the wind: the precipitation model's surface winds, which `solve_cloudy_climate()` passes from each pass to the next, or without them the mean winds of the pressure belts. The curl of the wind's stress over the year drives Stommel's gyres, which crowd against the western sides of the seas in boundary currents. The northern subtropical gyres turn clockwise and the subpolar ones anticlockwise (the other way in the south). So warm water flows polewards along the eastern coasts of the continents in the subtropics, cold water equatorwards along them past 40°, and slow return flows cross the seas. The currents carry their water's heat between the cells (`climate.ocean_currents` scales them; 0 for none).

<p align="center"><img src="../images/map-currents.gif" alt="Tracers drifting along the gyres of the oceans" width="40%"></p>
<p align="center"><sub>The currents as tracers in the viewer: the gyres, and their boundary currents along the western sides of the seas.</sub></p>

Where the wind drives the top of the sea away from a coast (Ekman transport), colder water rises from below instead (`upwelling()`, m/s; `climate.upwelling` scales it). The heat it takes, the deep ocean gives back to the seas of the same latitudes over the next year, so the zonal means stay the energy balance's.

With the defaults:

* the gyres flow at up to 2 cm/s, as fast as a cell-wide mean of the Earth's (the Gulf Stream runs at a metre per second, but is 100 km wide);
* the seas where the wind blows away from the coasts are 1–1.5 K colder than the rest of their latitudes, and the subpolar seas off the eastern coasts of the continents about a kelvin colder;
* the coasts by the cold seas get some 5% less rain, and the land under 250 mm a year grows from 27 to 28%;
* the planet hardly changes: 0.1 K warmer, and half a kelvin at the poles.

On the Earth these contrasts are larger (5–8 K across the subtropical seas): the diffusion of the energy balance, which stands for the atmosphere's heat transport, damps the anomalies of single cells several times more strongly than the air over the sea does.

## Precipitation

The energy balance has temperatures but no winds. `Precipitation` diagnoses them, carries water vapour along them, condenses it into clouds that drift with the wind and rains them out, through the year, on the climate's mesh ([`precipitation.hpp`](../../include/sphorex/climate/precipitation.hpp)).

### Winds

* **Pressure belts.** At every snapshot the thermal equator is where the zonal mean temperature peaks, times `precip.belt_shift`: it follows the seasons, but less than the heat does, so the subtropics stay under the dry highs most of the year and have deserts (at 1 the rain reaches them every summer). The intertropical low sits on it, the subtropical highs `precip.hadley_edge_deg` poleward (wider on slowly turning planets), the subpolar lows near 60° and the polar highs at the poles. Those are shallow highs of cold air, `precip.polar_high` of the subtropical highs' strength in a polar cap's coldest season and none in its warmest, when the subpolar lows reach the pole.
* **Monsoons.** Land warmer than the sea of its latitude, beyond what it is over the year, adds a thermal low, and colder land a high (`precip.thermal_pressure_per_k`: 0.1, so 10 K of summer land against its sea deepen the pressure by half the step from the intertropical low to the subtropical highs). That gives monsoons and winter highs. It is against the sea, and only by the seasons, so that land a little warmer than the sea all year draws no low all year.
* **Surface winds.** Air flows down the pressure gradient, turned by the spin (`precip.max_deflection_deg`, `precip.wind_speed_ms`), so trade winds, westerlies and polar easterlies emerge.
* **Winds aloft.** Higher up the wind turns westerly where it gets colder towards the pole (the thermal wind, times `precip.thermal_wind`), which gives the mid-latitudes jets, some 20–35 m/s at 10 km and strongest in winter. `wind_aloft_sample()` is the wind at any height. The low clouds ride `precip.cloud_wind_scale` (1.4) times the surface wind: there the westerlies carry the mid-latitudes' clouds at some 15 m/s, about as on the Earth.

<p align="center"><img src="../images/map-wind.gif" alt="Tracers drifting along the winds over the planet seen from orbit" width="40%"></p>
<p align="center"><sub>The surface winds as tracers: the trade winds towards the thermal equator and the westerlies past the subtropical highs.</sub></p>

### Water

Each cell holds a column of vapour and one of cloud water:

* **Evaporation.** Open sea evaporates towards saturation at the sea's temperature (Clausius–Clapeyron: `precip.vapor_at_0c_mm`, `precip.vapor_per_k`, `precip.evaporation_days`). Sea ice stops it. Land evaporates through a soil bucket (`precip.soil_capacity_mm`) that rain fills, so dry land stays dry.
* **Condensation.** Vapour above `precip.condensation_humidity` of saturation condenses into clouds within hours, and so does rising air: air rises where winds converge (`precip.boundary_layer_km`) and where they blow up a slope, and it loses its vapour over a height of about 2.2 km.
* **Storms.** The travelling storms of the mid-latitudes lift the air too, beyond the mean ascent of the season, as strongly as the thermal wind that feeds them (`precip.storm_ascent_mm_s`), only past the Hadley cells. So they rain on the storm tracks and on the poleward side of the subtropics while the deserts under the highs stay dry.
* **Drift.** The clouds ride a faster wind than the vapour, so they drift away from where they formed: off the sea onto the coasts and up the windward slopes. Both are mixed by eddies (`precip.mixing_m2_per_s`). In dry air the clouds evaporate back (`precip.cloud_dissipation_hours`), and sinking air dissolves them.
* **Rain.** Cloud water above `precip.autoconversion_mm` rains out in `precip.precipitation_hours`: only thick clouds rain. Below 0 °C it falls as snow, and that snow feeds the ice sheets of [`Glaciation`](ice-ages.md).
* **Cloud cover.** The cloud water sets the cloud cover (`precip.cloud_cover_mm` hides 63% of the sky at 15 °C). In cold air thin ice clouds cover as much sky with less water, so polar skies stay cloudy.

`ClimateMap::column_field()` interpolates any per-cell field, such as the annual precipitation, to the planet's columns. The latent heat of the rain does not feed back on the temperatures; the clouds do (see [Clouds in the climate](clouds.md#clouds-in-the-climate)).

### What it gives

Cloudy, wet tropics under the thermal equator; clear skies and deserts under the subtropical highs, in continental interiors and in the lee of mountains; cloudier, wetter mid-latitude storm tracks; and polar skies about half clouded under little snow (some 7 cm of water a year near the poles).

<p align="center"><img src="../images/map-rain.jpg" alt="The rain and snow over the planet seen from orbit, wet under the thermal equator and dry under the subtropical highs" width="40%"></p>
<p align="center"><sub>The rain and snow of the moment: a wet band under the thermal equator, dry subtropics, and the storm tracks further out.</sub></p>

With the default planet:

| | The default planet | The Earth |
|---|---|---|
| Precipitation, all of the planet | about 1.0 m a year | about 1 m |
| Sky clouded | about half | two thirds |
| On land | 1.15 m a year | some 0.75 m |
| Under the thermal equator | 2.5–2.7 m | |
| Within 10° of the equator | | 1.6–2.0 m |
| 10–20° from it | 0.8–0.9 m | 1.1 m |
| Under the subtropical highs | 0.6–0.7 m | |
| In the storm tracks | 0.8–1.1 m, less towards the poles | |
| Land that is desert (under 250 mm) | about an eighth | |

* **Clouds.** The sky is less clouded than the Earth's: the decks of stratocumulus over cool subtropical seas and the low clouds of the polar seas are missing.
* **Land.** It gets more rain than the Earth's: a third of the default planet's land lies within 10° of the equator, where it rains 2.3 m. On the Earth that is an eighth of the land, where it rains some 2 m.
* **The intertropical rain is still too narrow.** Its thermal equator follows the warmest latitude, which with seas 75 m deep moves only some 11° either way, by half. Within 20° of the equator, where the sun is high all year, summer land is hardly warmer than its sea, so the monsoons there are weak. Further out it is as on the Earth: summer land is 4 K warmer than its sea at 20–30°, 9 K at 30–50°.
