# Procedural planets

Part of the [Sphorex reference](REFERENCE.md).

Planets are six libraries on top of the core, each with its own folder, target and namespace:

| Library | Contents | On top of |
|---|---|---|
| `sphorex::terrain` | The plates, the relief and the sea | the core |
| `sphorex::star` | The star, the orbit, the spin and their slow cycles, and the moon | the core |
| `sphorex::climate` | The temperatures, the sea ice, the winds and the rain of a terrain under its star | `terrain`, `star` |
| `sphorex::clouds` | The clouds, and the climate solved under them | `climate` |
| `sphorex::surface` | What that climate leaves on the ground: the ice ages, the rivers and lakes, and the biomes | `clouds` |
| `sphorex::procgen` | The whole planet: its parameters by name, every model in order, and what a deep planet takes from them | `surface` |

<p align="center"><img src="images/modules.svg" alt="The planet libraries and what each builds on: terrain and star feed the climate, then the clouds, the surface and procgen" width="90%"></p>
<p align="center"><sub>The libraries of the planets, each on top of those its arrows come from.</sub></p>

Each is declared in `CMakeLists.txt` with `sphorex_add_module(name DEPENDS … SOURCES … [THREADS] [VECTORIZED])`, which gives it its alias `sphorex::name`, links its threads and lets GCC vectorize its loops; a new module is one more call, and it is installed and exported with the others.

The terrain and the star depend neither on each other nor on the climate, so each can be used alone: a terrain lit by its star only needs `sphorex::terrain` and `sphorex::star`. Linking `sphorex::procgen` brings all of them, and `<sphorex/procgen.hpp>` includes them.

They work on the planet in columns: every surface cell of a depth is one, with the elevation of the relief at its middle. The cells of a metre are `DeepTerrain`'s.

Two numberings run through them, and `sphorex/index.hpp` keeps them apart. A `ColumnIndex` is a column of the planet, an element of `ColumnPlanet::columns()` and the same index in every model given per column (`ClimateMap`, `Rivers`, `Biomes`); a `MeshCellIndex` is a cell of the climate's coarser mesh (`ClimateMap::mesh()`, `YearlyField`, `Precipitation`). Each reads as its number, so it indexes vectors and compares with counts, but is made from one only explicitly (`ColumnIndex{c}`), so where `ClimateMap` takes one kind the other does not compile; `map.columns()` and `map.cells()` give them for a range-for. A field with one value per vertex of a mesh is a `VertexField`, which only the functions that interpolate between vertices take (`SurfaceMesh::at_vertices()`, `ClimateMap::column_vertex_field()`, `CloudField::at()`). Times are in days from t = 0; a year, as in `ice_age_years`, `glacial.step_years` or the moon's `node_regression_years`, is a year of the planet (`StarSystem::year_days()`), and amounts per year (precipitation, runoff, mass balance) are per year of the planet.

## Parameters

Every value is a parameter. `PlanetConfig` bundles `TectonicParams`, `ColumnTerrainParams` (the columns and the range of their relief), the `SeaLevel` and the parameters of the star, the moon, the climate, the precipitation, the ice age (`glacial.*`), the clouds and the rivers, and each field has a dotted name (`seed`, `plate_count`, `relief.trench_depth_km`, `grid.depth`, `sea.mode`, `sea.value`, …). `set_parameter`, `load_parameters` and `save_parameters` change them by name or from a `name = value` file, without recompiling. `list_parameters` gives each with its value, its description and the models it feeds (`Affects`: terrain, sea, star, moon, climate, the clouds' genera, ice age, clouds, rivers, biomes), and `changed(a, b)` the models fed by the parameters two configurations differ in. The sea level is either an elevation (`SeaLevel::at_elevation`) or a target fraction of the surface under water (`SeaLevel::ocean_fraction`); `sea_level_km()` tells where it stands. A planet (`ColumnPlanet`) is a terrain (`ColumnTerrain`), which never changes, under a sea. The terrain holds the columns and `flooded_fraction(km)`, how much a sea at that elevation would cover; `column_at(dir)` finds the column towards a direction, and `planet.is_sea(column)` tells whether it is under water. Planets share it: `ColumnPlanet(terrain, sea)` puts a sea over a terrain already built, and `with_sea_level(SeaLevel)` gives the planet with its sea elsewhere, without generating or copying the terrain. `planet.terrain()` and `planet.sea()` give both halves back.

```cpp
#include <sphorex/terrain.hpp>
using namespace sphorex::terrain;

TectonicParams tp{.seed = 42, .plate_count = 14, .continental_fraction = 0.3};
TectonicPlanet tectonics(tp);

ColumnTerrainParams columns;  // depth 8: 6144 columns
ColumnPlanet planet(tectonics, columns, SeaLevel::ocean_fraction(0.7));

bool wet = planet.is_sea(planet.columns()[planet.column_at(dir)]);

planet = planet.with_sea_level(SeaLevel::at_elevation(-1.5));  // move the sea, same terrain
```

## The whole planet

`build_planet_models()` runs every model of a `PlanetConfig` in order (terrain, star, moon, climate and precipitation, clouds, rivers, biomes) and returns them as a `PlanetModels`. With a number of years it runs an ice age first (`Glaciation`): the climate and the star are those at its end, and the sea of `planet` is lowered by the water of the ice sheets, so the rivers reach the coast of the ice age; `climate_planet` keeps the sea of the configuration, on which the climate is solved. Every model is a `shared_ptr` to a model that never changes, the moon null when there is none. Given the planet built before, it takes from it whatever does not depend on what changed: the terrain stays when only the sea moves (and the climate goes on from the previous one), the climate when only `clouds.*` or `rivers.*` change, a longer ice age goes on from the previous one, and the star and the moon stay when nothing of theirs changed. A model kept is the same object as before, so comparing the pointers tells what was built again. What it keeps follows from `changed()`, so a new parameter only needs its `Affects`; `same_terrain()` and `same_climate()` tell what a change of configuration keeps. Of `clouds.*`, those that make the clouds' genera (`lowest_base_km`, `water_content_g_m3`, `cloud_km`, `high_depth_km`, `genus_feedback`) shade and warm the climate, so they solve it again; a test checks that the others leave it as it is, bit by bit. Given a `ProgressSpan` of a `Progress` (`sphorex/progress.hpp`), it reports how far it has gone, each model a share as `planet_models_cost()` weighs them, and names the model under way; another thread can read it, or cancel it, and the build then throws `Cancelled` before the next model (or the next glacial step of an ice age). The viewer builds its planet with it.

```cpp
PlanetConfig config;
config.sea = SeaLevel::ocean_fraction(0.7);
PlanetModels planet = build_planet_models(config);
config.rivers.budyko_omega = 3.0;
planet = build_planet_models(config, 0.0, &planet);         // only the rivers run again
PlanetModels later = build_planet_models(config, 5000.0, &planet);  // after 5000 years of ice age
```

## The deep planet

`build_deep_planet()` ([`deep_planet.hpp`](../include/sphorex/procgen/deep_planet.hpp)) goes on from the models to a planet of cells of a metre: their climate at any place (`DeepClimate`), the valleys that water cuts (`DeepValleys`), the rivers and lakes (`DeepWaters`) and the `DeepTerrain` with all of them, topped by the biomes and with what stands on it. A `DeepPlanetConfig` holds what it has over the `PlanetConfig`: the ball, the terrain's detail, the valleys, the rivers and the cover. With a folder, the valleys and the rivers are kept there and read the next time. Given the planet built before, only the ground is made again when the `PlanetConfig` is the same; `same_ground(a, b)` tells whether even that is needed. The top of its ground and what stands on it can be of one's own: see [Extending](extending.md).

```cpp
DeepPlanetConfig deep;
deep.caves.depth_m = 0.0;                                   // no caves
DeepPlanet planet = build_deep_planet(config, deep, "cache");
double metres = planet.terrain->elevation(dir, 0);          // over the sea level
deep.rivers.min_discharge_m3s = 500.0;
planet = build_deep_planet(config, deep, "cache", &planet);  // the same models, another ground
```

Its parameters have names too, `deep.*`: `set_parameter`, `load_parameters` and `save_parameters` take both configurations, and read the files of the viewer without its own parameters (`is_viewer_parameter()`).

## Threads

The climate (`ClimateMap`) and the water cycle (`Precipitation`) step their mesh cells on several threads (`std::thread`; every library but `sphorex_star` links `Threads::Threads`). On them too, `SurfaceMesh` works out its cells and their neighbours, `TectonicPlanet` measures its plates, `ColumnPlanet` samples the terrain and sorts its elevations, `Rivers` works out the water of each column, and `CloudField` the winds and the storms of a moment. The cells are split into fixed blocks of 256, so the results are the same with any number of threads; a mesh of fewer than two blocks runs on one. They use as many threads as the hardware has, or `SPHOREX_THREADS` when that environment variable is set to a positive number (`SPHOREX_THREADS=1` runs on the calling thread alone). The loops of the climate and of the water cycle also take several cells at once, and those of the noise several points (`GradientNoise` over a span of them, or over the octaves of one: `octaves`, `octaves3`, `fbm`, `fbm3`), up to four with AVX2 when built with GCC for x86-64 Linux, which is chosen as the program starts; the results do not depend on it.
