# Ice ages

Part of the [Sphorex reference](../REFERENCE.md).

`Glaciation` grows ice sheets on land over thousands of years. The orbit and spin drift in slow cycles (`cycles.*`, from the star system's own values): the spin axis precesses (`cycles.precession_kyr`), so the season of the closest approach to the star moves; the obliquity nods (`cycles.obliquity_amplitude_deg`, `cycles.obliquity_kyr`); the eccentricity breathes (`cycles.eccentricity_amplitude`, `cycles.eccentricity_kyr`); `orbital_state(params, cycles, years)` gives the star system at any time. Every glacial step (`glacial.step_years`) solves the climate for the orbit and the ice of that time, starting from the previous climate and under the previous step's clouds, and takes the mass balance of each cell's land from its year: snowfall where the surface is below `precip.snow_temperature_c`, the precipitation of that climate (below; or, with `glacial.snowfall_from_precipitation = false`, a formula that gives less snow in colder air: `glacial.snowfall_m_per_year`, `glacial.snowfall_per_k`), and melt per degree-day above it (`precip.melt_mm_per_degree_day`, in mm of water, the same as the snowpack of the rivers). The surface is at the height of the rock plus the ice, so a thick sheet cools itself: ice begets ice. The ice flows to its neighbours, downhill along its own surface (`glacial.ice_flow_per_kyr`), calves into the sea, and whitens and raises the land in the next climate. `sea_level_change_m()` is the drop of the sea the ice sheets cause. It is not applied to `planet()`, on which the climate is solved: take it with a lower sea (`ColumnPlanet::with_sea_level`) to run the rivers out to the coast of the ice age, as the viewer does, and `history()` keeps one record per step: orbit, temperature, ice sheets, sea ice and sea level. `star()` is the star system at `years()`, and `climate()` its climate with its precipitation, always both: with the snowfall formula the precipitation is solved once at the end of `advance()` and does not feed the climate.

<p align="center"><img src="../images/ice-sheet.jpg" alt="A high plateau under snow, white to the horizon, with rock on its steepest slopes" width="60%"></p>
<p align="center"><sub>Snow where the ground never thaws, on a plateau some 6.4 km high (the default planet, without an ice age).</sub></p>

```cpp
#include <sphorex/surface.hpp>
using namespace sphorex::surface;

auto shared_planet = std::make_shared<const ColumnPlanet>(planet);
Glaciation ice_age(shared_planet, star, ClimateParams{}, GlacialParams{});
ice_age.advance(40'000.0);                           // 40 glacial steps of 1000 years
double sea = ice_age.sea_level_change_m();           // e.g. -15 m
const SurfaceClimate& then = ice_age.climate();      // the climate after them, with its precipitation
```
