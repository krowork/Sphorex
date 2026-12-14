// The rows of the panel on the planet: its relief, its star and its moon.
#include "panel_rows.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>

namespace sphorex::viewer::rows {

/// The planet: its plates, its sea and how its relief fits the grid.
void add_planet_rows(PanelBuilder& b, const PanelView& view) {
    const ViewSettings& s = view.settings;
    // Captured by value: applying a slider replaces view.scene.
    // The sea of the settings: in an ice age, the planet before its ice
    // sheets lowered the sea.
    const std::shared_ptr<const terrain::VoxelPlanet> pp =
        view.scene.glaciation ? view.scene.glaciation->planet() : view.scene.planet;
    const terrain::VoxelPlanet& planet = *pp;
    using T = terrain::TectonicParams;
    const T& t = s.config.tectonics;

    b.header(Section::Planet, "PLANET");
    b.sw(Toggle::Planet, true, "on", 0, false, kSwitchX);
    b.param("seed", 1, std::max(1000.0, double(t.seed)), 1, in_tectonics, &T::seed, fixed("%.0f"));
    b.param("plates", 2, std::max(64.0, double(t.plate_count)), 1, in_tectonics, &T::plate_count, fixed("%.0f"));
    b.param("continental", 0, 1, 0.01, in_tectonics, &T::continental_fraction, [pp](double v) {
        return fmt("%.0f%%", v * 100.0) + fmt(" (got %.0f%%)", pp->terrain().continental_fraction() * 100.0);
    });
    // The sea moves in whole shells and keeps the terrain (cheap: live).
    const bool by_fraction = s.config.sea.mode == terrain::SeaLevel::Mode::OceanFraction;
    b.slider({by_fraction ? "sea (ocean %)" : "sea (km)", 0, double(planet.grid().layers().num_shells()), 1,
              double(planet.sea_shells()), true,
              [pp](double v) {
                  const auto k = static_cast<std::uint32_t>(v);
                  return fmt("%.2f km", pp->terrain().boundary_elevation_km(k)) +
                         fmt("  ocean %.0f%%", pp->terrain().flooded_fraction(k) * 100.0);
              },
              [pp, by_fraction](ViewSettings& n, double v) {
                  const auto k = static_cast<std::uint32_t>(v);
                  n.config.sea = by_fraction ? terrain::SeaLevel::ocean_fraction(pp->terrain().flooded_fraction(k))
                                                    : terrain::SeaLevel::at_elevation(pp->terrain().boundary_elevation_km(k));
              }});
    b.labelled("sea in");
    b.sw(Toggle::SeaMode, by_fraction, "km", 0, false, kSwitchX, "ocean %");
    b.labelled("water");
    b.sw(Toggle::Water, s.show_water, s.show_water ? "shown" : "hidden", 0, false, kSwitchX);
    b.text(kDim, "relief         %.1f .. %.1f km%s, %.2f km/shell", planet.terrain().min_elevation_km(),
           planet.terrain().max_elevation_km(), s.config.voxels.fit_elevation_range ? " (fit)" : "", planet.terrain().km_per_shell());
    b.param("equalization", 0, 1, 0.05, in_voxels, &terrain::VoxelTerrainParams::equalization, fixed("%.2f"));
    b.param("sky", 0, 30, 1, in_voxels, &terrain::VoxelTerrainParams::sky_km, fixed("%.0f km over the highest peak"));
}

/// The plates, their motion and the noise on the boundaries and the terrain;
/// the terrain (and the climate) is rebuilt.
void add_tectonics_rows(PanelBuilder& b, const PanelView& view) {
    using T = terrain::TectonicParams;
    const T& t = view.settings.config.tectonics;
    b.header(Section::Tectonics, "TECTONICS");
    b.text(kDim, "plates (all rebuild the terrain):");
    b.param("plate sizes", 0, 1, 0.05, in_tectonics, &T::plate_size_variation, fixed("%.2f (0 = alike)"));
    b.param("plate spread", 1, 32, 1, in_tectonics, &T::plate_center_candidates, fixed("%.0f"));
    b.param("radius", 1000, 20000, 100, in_tectonics, &T::planet_radius_km, fixed("%.0f km"));
    b.text(kDim, "motion and boundaries:");
    // The speeds keep min <= max: moving one past the other drags it along.
    b.slider({"slowest plate", 0, 2, 0.05, t.min_plate_speed, false, fixed("%.2f"), [](ViewSettings& n, double v) {
                  n.config.tectonics.min_plate_speed = v;
                  n.config.tectonics.max_plate_speed = std::max(n.config.tectonics.max_plate_speed, v);
              }});
    b.slider({"fastest plate", 0, 2, 0.05, t.max_plate_speed, false, fixed("%.2f"), [](ViewSettings& n, double v) {
                  n.config.tectonics.max_plate_speed = v;
                  n.config.tectonics.min_plate_speed = std::min(n.config.tectonics.min_plate_speed, v);
              }});
    b.param("speed effect", 0, 1, 0.05, in_tectonics, &T::speed_influence, fixed("%.2f (0 = none)"));
    b.param("transform at", 0, 2, 0.05, in_tectonics, &T::transform_ratio, fixed("%.2f normal/shear"));
    b.param("boundary warp", 0, 0.5, 0.01, in_tectonics, &T::boundary_warp, fixed("%.2f radius"));
    b.param("warp freq.", 0.5, 8, 0.1, in_tectonics, &T::boundary_warp_frequency, fixed("%.1f"));
    b.param("warp octaves", 1, 8, 1, in_tectonics, &T::boundary_warp_octaves, fixed("%.0f"));
    b.text(kDim, "noise on features and terrain:");
    b.param("feature var.", 0, 1, 0.05, in_tectonics, &T::feature_variability, fixed("%.2f"));
    b.param("feature freq.", 0.5, 12, 0.5, in_tectonics, &T::feature_frequency, fixed("%.1f"));
    b.param("feature oct.", 1, 8, 1, in_tectonics, &T::feature_octaves, fixed("%.0f"));
    b.param("roughness", 0, 1, 0.05, in_tectonics, &T::roughness_km, fixed("%.2f km"));
    b.param("rough. freq.", 1, 32, 0.5, in_tectonics, &T::roughness_frequency, fixed("%.1f"));
    b.param("rough. oct.", 1, 8, 1, in_tectonics, &T::roughness_octaves, fixed("%.0f"));
}

/// Every feature's shape; the terrain (and the climate) is rebuilt.
void add_relief_rows(PanelBuilder& b) {
    using R = terrain::ReliefParams;
    b.header(Section::Relief, "RELIEF");
    b.text(kDim, "base levels (all rebuild the terrain):");
    b.param("continents", -1, 3, 0.1, in_relief, &R::continental_elevation_km, fixed("%+.1f km"));
    b.param("ocean floor", -8, -1, 0.1, in_relief, &R::oceanic_elevation_km, fixed("%+.1f km"));
    b.param("shelf width", 50, 1000, 25, in_relief, &R::margin_width_km, fixed("%.0f km"));
    b.param("land swell", 0, 4, 0.1, in_relief, &R::continental_variation_km, fixed("+-%.1f km"));
    b.param("floor swell", 0, 5, 0.1, in_relief, &R::oceanic_variation_km, fixed("+-%.1f km"));
    b.param("swell freq.", 0.5, 6, 0.1, in_relief, &R::base_variation_frequency, fixed("%.1f (higher = smaller)"));
    b.param("swell octaves", 1, 8, 1, in_relief, &R::base_variation_octaves, fixed("%.0f"));
    b.text(kDim, "converging plates:");
    b.param("collision", 0, 10, 0.1, in_relief, &R::collision_height_km, fixed("%.1f km high"));
    b.param("collision w.", 50, 1000, 25, in_relief, &R::collision_width_km, fixed("%.0f km"));
    b.param("trench", 0, 10, 0.1, in_relief, &R::trench_depth_km, fixed("%.1f km deep"));
    b.param("trench offset", 0, 300, 10, in_relief, &R::trench_offset_km, fixed("%.0f km"));
    b.param("trench w.", 20, 400, 10, in_relief, &R::trench_width_km, fixed("%.0f km"));
    b.param("volcanic arc", 0, 8, 0.1, in_relief, &R::volcanic_arc_height_km, fixed("%.1f km high"));
    b.param("v. arc offset", 0, 600, 10, in_relief, &R::volcanic_arc_offset_km, fixed("%.0f km inland"));
    b.param("v. arc w.", 20, 500, 10, in_relief, &R::volcanic_arc_width_km, fixed("%.0f km"));
    b.param("island arc", 0, 8, 0.1, in_relief, &R::island_arc_height_km, fixed("%.1f km high"));
    b.param("i. arc offset", 0, 500, 10, in_relief, &R::island_arc_offset_km, fixed("%.0f km"));
    b.param("i. arc w.", 20, 400, 10, in_relief, &R::island_arc_width_km, fixed("%.0f km"));
    b.text(kDim, "spreading and sliding plates:");
    b.param("ridge", 0, 5, 0.1, in_relief, &R::ridge_height_km, fixed("%.1f km high"));
    b.param("ridge w.", 100, 3000, 50, in_relief, &R::ridge_width_km, fixed("%.0f km"));
    b.param("rift", 0, 5, 0.1, in_relief, &R::rift_depth_km, fixed("%.1f km deep"));
    b.param("rift w.", 20, 400, 10, in_relief, &R::rift_width_km, fixed("%.0f km"));
    b.param("rift shoulder", 0, 3, 0.1, in_relief, &R::rift_shoulder_height_km, fixed("%.1f km high"));
    b.param("shoulder off.", 20, 500, 10, in_relief, &R::rift_shoulder_offset_km, fixed("%.0f km"));
    b.param("transform", 0, 2, 0.05, in_relief, &R::transform_height_km, fixed("%.2f km high"));
    b.param("transform w.", 10, 300, 10, in_relief, &R::transform_width_km, fixed("%.0f km"));
}

/// Time, orbit and star.
void add_star_rows(PanelBuilder& b, const PanelView& view, const star::StarSystem& star) {
    const star::StarSystemParams& p = star.params();
    const double year = star.year_days();
    const double year_index = std::floor(view.time_days / year);
    b.header(Section::Star, "STAR");
    b.labelled("light");
    b.sw(Toggle::StarLight, view.display.star_light, "camera", 0, false, kSwitchX, "star");
    if (view.display.star_light) {
        b.labelled("starlight");
        b.sw(Toggle::DailyMean, view.display.daily_mean, "instant", 0, false, kSwitchX, "daily mean");
    }
    b.labelled("music");
    b.sw(Toggle::Music, view.display.music, "off", 0, false, kSwitchX, "seasons");
    b.labelled("far stars");
    b.sw(Toggle::Constellations, view.display.constellations, "constellations", 0, false, kSwitchX);
    b.text(kDim, "date           year %.0f, day %.2f of %.1f", year_index + 1.0, view.time_days - year_index * year, year);
    const double sol = star.solar_day_hours();
    char day[48];
    if (std::isinf(sol)) std::snprintf(day, sizeof day, "tidally locked");
    else std::snprintf(day, sizeof day, "%.2f h", sol);
    b.text(kDim, "day            sidereal %.2f h, solar %s", p.sidereal_day_hours, day);
    b.text(kDim, "star           %.2f solar masses, %.2f luminosities", p.star_mass_solar, p.star_luminosity_solar);
    b.text(kDim, "orbit          a %.2f AU, e %.3f, now %.3f AU", p.semi_major_axis_au, p.eccentricity,
           star.star_distance_au(view.time_days));
    b.text(kDim, "axis           obliquity %.1f deg%s", p.obliquity_deg, p.obliquity_deg > 90.0 ? " (retrograde)" : "");
    b.text(kDim, "subsolar       lat %+.1f deg, %.0f W/m2", star.subsolar_latitude(view.time_days) * kRadToDeg,
           star.flux(view.time_days));
    b.text(kDim, "daily mean     N pole %.0f, equator %.0f, S pole %.0f W/m2",
           star.daily_mean_irradiance(view.time_days, 0.5 * kPi), star.daily_mean_irradiance(view.time_days, 0.0),
           star.daily_mean_irradiance(view.time_days, -0.5 * kPi));

    // Star, orbit and spin: the climate is rebuilt, the terrain is kept.
    using S = star::StarSystemParams;
    b.text(kDim, "star (rebuild the climate):");
    b.param("luminosity", 0, 2, 0.01, in_star, &S::star_luminosity_solar,
            [](double v) { return v > 0.0 ? fmt("%.2f solar", v) : std::string("from the mass"); });
    b.param("star mass", 0.1, 3, 0.05, in_star, &S::star_mass_solar, fixed("%.2f solar masses"));
    b.param("distance", 0.3, 3, 0.01, in_star, &S::semi_major_axis_au, fixed("%.2f AU"));
    b.param("day length", 2, 240, 0.5, in_star, &S::sidereal_day_hours, fixed("%.1f h sidereal"));
    const bool random = view.settings.config.star_system.random;
    b.labelled("orbit, spin");
    b.sw(Toggle::StarRandom, !random, "from seed", 0, false, kSwitchX, "set");
    if (random) {
        b.param("max eccentric.", 0, 0.5, 0.01, in_star, &S::max_eccentricity, fixed("%.2f (random up to)"));
        b.param("max obliquity", 0, 90, 1, in_star, &S::max_obliquity_deg, fixed("%.0f deg (random up to)"));
    } else {
        b.param("eccentricity", 0, 0.6, 0.005, in_star, &S::eccentricity, fixed("%.3f"));
        b.param("start anomaly", 0, 359, 1, in_star, &S::mean_anomaly_deg, fixed("%.0f deg (0 = periapsis)"));
        b.param("obliquity", 0, 180, 0.5, in_star, &S::obliquity_deg,
                [](double v) { return fmt("%.1f deg", v) + (v > 90.0 ? " (retrograde)" : ""); });
        b.param("axis azimuth", 0, 359, 1, in_star, &S::axis_azimuth_deg, fixed("%.0f deg from periapsis"));
        b.param("rotation", 0, 359, 1, in_star, &S::rotation_deg, fixed("%.0f deg at t = 0"));
    }
}

/// The moon: where it is, how it shines, and why it is not there.
void add_moon_rows(PanelBuilder& b, const PanelView& view, const procgen::PlanetModels& models) {
    b.header(Section::Moon, "MOON");
    const star::MoonParams& set = view.settings.config.moon;
    b.labelled("moon");
    b.sw(Toggle::Moon, set.present, "off", 0, false, kSwitchX, "on");
    if (!set.present) return;
    const double t = view.time_days;
    if (const std::optional<star::Moon>& moon = models.moon) {
        const double phase = moon->phase(t);
        b.text(kDim, "now            %s, %.0f%% lit", star::phase_name(phase), 100.0 * moon->illuminated_fraction(t));
        b.text(kDim, "distance       %.0f km, %.2f deg across", moon->distance_km(t),
               2.0 * moon->angular_radius(t) * kRadToDeg);
        b.text(kDim, "month          sidereal %.2f d, synodic %.2f d", moon->sidereal_month_days(),
               moon->synodic_month_days());
        b.text(kDim, "mass           %.4f of the planet's", moon->mass_kg() / moon->planet_mass_kg());
        const double on_moon = moon->starlight_on_moon(t);
        const double under = [&] {
            // Where its shadow falls hardest: under it, on the planet.
            const Vec3 below = moon->position_km(t).normalized() * moon->planet_radius_km();
            return moon->starlight_at(t, below);
        }();
        if (on_moon < 1.0) {
            b.text(kAccent, on_moon <= 0.0 ? "eclipse        of the moon, total"
                                           : "eclipse        of the moon, partial");
        } else if (under < 1.0) {
            const double star = moon->star_system().star_angular_radius(t);
            const double own = std::asin(moon->params().radius_km / (moon->distance_km(t) - moon->planet_radius_km()));
            b.text(kAccent, "eclipse        of the star, %s: %.0f%% hidden under it",
                   under <= 0.0 ? "total" : own < star ? "annular" : "partial", 100.0 * (1.0 - under));
        }
    } else if (models.moon_fate == star::MoonFate::Torn) {
        b.text(kAccent, "none: inside the Roche limit the tides tear it apart");
    } else if (models.moon_fate == star::MoonFate::Escaped) {
        b.text(kAccent, "none: past half the Hill sphere the star takes it");
    } else {
        b.text(kDim, "none");
    }
    using M = star::MoonParams;
    b.text(kDim, "moon (the climate is kept):");
    b.param("moon distance", 10000, 1500000, 1000, in_moon, &M::semi_major_axis_km, fixed("%.0f km"));
    b.param("moon radius", 100, 5000, 10, in_moon, &M::radius_km, fixed("%.0f km"));
    b.param("moon density", 1, 8, 0.05, in_moon, &M::density_g_cm3, fixed("%.2f g/cm3"));
    b.param("moon eccentr.", 0, 0.6, 0.005, in_moon, &M::eccentricity, fixed("%.3f"));
    b.labelled("moon goes");
    b.sw(Toggle::MoonRetrograde, set.retrograde, "prograde", 0, false, kSwitchX, "retrograde");
    b.param("moon tilt", 0, 90, 0.5, in_moon, &M::inclination_deg, fixed("%.1f deg from the planet's orbit"));
    b.param("moon albedo", 0, 1, 0.01, in_moon, &M::albedo, fixed("%.2f"));
    b.param("planet density", 1, 15, 0.05, in_moon, &M::planet_density_g_cm3,
            fixed("%.2f g/cm3 (its mass, for the month)"));
    b.param("node regress.", 0, 100, 0.1, in_moon, &M::node_regression_years,
            [](double v) { return v > 0.0 ? fmt("%.1f years a turn", v) : std::string("none"); });
    b.param("apsis precess.", 0, 100, 0.05, in_moon, &M::apsidal_precession_years,
            [](double v) { return v > 0.0 ? fmt("%.2f years a turn", v) : std::string("none"); });
    b.labelled("orbit angles");
    b.sw(Toggle::MoonRandom, !set.random, "from seed", 0, false, kSwitchX, "set");
    if (!set.random) {
        b.param("moon node", 0, 359, 1, in_moon, &M::node_longitude_deg, fixed("%.0f deg from periapsis"));
        b.param("moon periapsis", 0, 359, 1, in_moon, &M::periapsis_argument_deg, fixed("%.0f deg from the node"));
        b.param("moon anomaly", 0, 359, 1, in_moon, &M::mean_anomaly_deg, fixed("%.0f deg at t = 0"));
    }
}

}  // namespace sphorex::viewer::rows
