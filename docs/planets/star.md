# Star, orbit and moon

Part of the [Sphorex reference](../REFERENCE.md).

## Star and orbit

`StarSystem` puts the planet on a Keplerian orbit around a star and gives it a spin axis tilted from the orbit normal, all seen from the planet: the planet stays still in its own frame (the grid frame, spin axis along +z) and the star moves across its sky. Everything is a pure function of the time in days: `star_direction(t)` is the unit vector to the star in the planet's frame, and `star_distance_au(t)`, `subsolar_latitude(t)`, `flux(t)` and `irradiance(t, dir)` follow from it. `daily_mean_irradiance(t, latitude)` averages the irradiance over one turn of the planet (polar day and night included), which is what drives seasons and climate. The star's luminosity is that of a main-sequence star of its mass (M^3.5) unless `star.luminosity_solar` gives another (0, the default, takes it from the mass). The climate is sensitive to it: to keep a planet temperate around another star, move it by the square root of the luminosity (`orbit.semi_major_axis_au`). The year comes from Kepler's third law (`semi_major_axis_au`, `star_mass_solar`), the position on the orbit from Kepler's equation, and the solar day from the sidereal day and the orbital motion. With `orbit.random = true` (the default) the eccentricity, phases, obliquity and axis azimuth are drawn from the planet's seed, bounded by `orbit.max_eccentricity` and `spin.max_obliquity_deg`; with `false` the values given are used. Its parameters are part of `PlanetConfig` (`star.*`, `orbit.*`, `spin.*`) and do not change the terrain.

<p align="center"><img src="../images/orbit-spin.gif" alt="The planet from orbit turning under its star: day, the terminator and night pass by" width="45%"></p>
<p align="center"><sub>The planet turning under its star, 15° a frame: the star's light where <code>irradiance</code> gives it, and night on the other side.</sub></p>

```cpp
#include <sphorex/star.hpp>
using namespace sphorex::star;

StarSystemParams sp;            // Sun-like star at 1 AU
sp.random = false;
sp.obliquity_deg = 30.0;
StarSystem star(sp);
Vec3 to_star = star.star_direction(100.25);    // day 100, 6 h
double noon = star.irradiance(100.25, to_star); // W/m² where the star is at the zenith
```

## Moon

`Moon` puts a moon around the planet (the Moon by default), and nothing of what it does is made up: it follows from the bodies and their orbits. Its orbit is Keplerian, tilted `moon.inclination_deg` (0 to 90°) from the planet's orbit, and it goes round the way the planet goes round the star, or the other way with `moon.retrograde = true` (as Triton goes round Neptune), which makes the synodic month shorter than the sidereal one; and its period comes from Newton's form of the third law, with the masses of the planet and the moon worked out from their radii and densities (`planet_radius_km`, `moon.planet_density_g_cm3`, `moon.radius_km`, `moon.density_g_cm3`): 27.28 days for the Moon, as two bodies alone (the Sun's pull, which makes the real 27.32, is left out, but for the slow turns of the nodes and the periapsis, `moon.node_regression_years` and `moon.apsidal_precession_years`, which turn the other way round the pole for a retrograde moon; as the periapsis runs ahead, the moon comes back to it a little later than to the same stars, 27.51 days). It is tidally locked: it turns once per orbit at a steady rate, so it rocks a little as it goes round (libration). `position_km(t)` is where it is in the planet's frame; `phase(t)`, `illuminated_fraction(t)` and `phase_angle(t)` come from where the star really is, so the synodic month (`synodic_month_days()`) is longer than the sidereal one for a prograde moon. `starlight_on_moon(t)` is the share of the star's disc that the planet leaves seen from the moon (an eclipse of the moon), and `starlight_at(t, point)` the share that the moon leaves seen from a point of the planet (an eclipse of the star, which is annular when the star's disc is the larger); `disc_seen()` gives the overlap from the true angular sizes, the star's from `star.radius_solar` (0 = that of a main-sequence star of its mass). A moon can only be where it can stay: `moon_fate()` says `Torn` inside the Roche limit, where the planet's tides tear it apart, and `Escaped` past half the Hill sphere, where the star takes it; `build_planet_models()` then leaves it out. With `moon.random = true` (the default) its node, its periapsis and where it starts are drawn from the planet's seed. Its parameters are `moon.*` in `PlanetConfig`; it raises no tides, so they change neither the terrain nor the climate.

<p align="center"><img src="../images/moon.jpg" alt="The full moon rising at dusk, its dark seas and bright highlands, through the viewer's binoculars" width="45%"></p>
<p align="center"><sub>The default moon, full, rising in the east as the star sets, through the viewer's binoculars.</sub></p>

```cpp
Moon moon(MoonParams{}, star, 6371.0);
double lit = moon.illuminated_fraction(100.0);         // 0 = new, 1 = full
Vec3 where = moon.position_km(100.0);                   // planet's frame
double shade = moon.starlight_at(100.0, where.normalized() * 6371.0);  // < 1 in an eclipse
```
