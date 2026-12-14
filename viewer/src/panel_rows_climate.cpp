// The rows of the panel on the climate: the ice ages, the weather, the rivers
// and the air seen from the surface.
#include "panel_rows.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <string>
#include <vector>

namespace sphorex::viewer::rows {

/// The climate and the model behind it.
void add_climate_rows(PanelBuilder& b, const PanelView& view, const climate::ClimateMap& m) {
    b.header(Section::Climate, "CLIMATE  (energy balance, land and sea)");
    b.text(kDim, "now            mean %.1f C, ice %.0f%% of the surface", m.global_mean_temperature(view.time_days),
           100.0 * m.ice_area(view.time_days));
    // Seasonal range at mid-latitudes: continentality.
    double land = 0.0, sea = 0.0, nl = 0.0, ns = 0.0;
    for (const MeshCellIndex i : m.cells()) {
        const double lat = std::abs(m.cell_latitude(i)) * kRadToDeg;
        if (lat < 25.0 || lat > 55.0) continue;
        const double range = m.cell_annual_max(i) - m.cell_annual_min(i);
        if (m.land_fraction(i) > 0.9) land += range, nl += 1.0;
        if (m.land_fraction(i) < 0.1) sea += range, ns += 1.0;
    }
    b.text(kDim, "seasons 25-55  land %.0f K, sea %.0f K (max - min)", nl > 0.0 ? land / nl : 0.0,
           ns > 0.0 ? sea / ns : 0.0);
    b.text(kDim, "year           mean %.1f C, ice all year %.0f%%", m.global_annual_mean_temperature(),
           100.0 * m.permanent_ice_area());
    b.text(kDim, "sea ice        %.0f%% of the surface now", 100.0 * m.sea_ice_area(view.time_days));
    if (m.permanent_ice_area() > 0.999) b.text(kAccent, "snowball planet");
    if (!m.converged()) b.text(kAccent, "climate spin-up stopped after %d years", m.spinup_years());

    // Every climate slider rebuilds the climate (not the terrain).
    using C = climate::ClimateParams;
    b.text(kDim, "radiation (all rebuild the climate):");
    b.param("greenhouse", 150, 230, 1, in_climate, &C::olr_a_wm2, [](double v) {
        const double usual = climate::ClimateParams{}.olr_a_wm2;
        return fmt("A %.0f W/m2", v) + (v < usual ? " (stronger)" : v > usual ? " (weaker)" : "");
    });
    b.param("IR per K", 1, 4, 0.05, in_climate, &C::olr_b_wm2k, fixed("B %.2f W/m2/K"));
    b.param("heat transport", 0, 1.5, 0.02, in_climate, &C::diffusion_wm2k, fixed("D %.2f W/m2/K"));
    b.param("cloud shade", 0, 0.9, 0.05, in_climate, &C::cloud_albedo, fixed("%.2f of the light"));
    b.param("cloud warming", 0, 100, 1, in_climate, &C::cloud_greenhouse_wm2, fixed("%.0f W/m2 full deck"));
    b.text(kDim, "surfaces:");
    b.param("albedo sea", 0, 1, 0.01, in_climate, &C::albedo_ocean, fixed("%.2f"));
    b.param("albedo land", 0, 1, 0.01, in_climate, &C::albedo_land, fixed("%.2f"));
    b.param("albedo ice", 0, 1, 0.01, in_climate, &C::albedo_ice, fixed("%.2f"));
    b.param("ice below", -30, 5, 0.5, in_climate, &C::ice_temperature_c, fixed("%.1f C"));
    b.param("ice blend", 0.2, 10, 0.1, in_climate, &C::ice_transition_k, fixed("%.1f K wide"));
    b.param("lapse rate", 0, 10, 0.1, in_climate, &C::lapse_rate_k_per_km, fixed("%.1f K/km"));
    b.param("start temp", -60, 40, 5, in_climate, &C::initial_temperature_c,
            [](double v) { return fmt("%.0f C", v) + (v < -20 ? " (snowball branch)" : ""); });

    b.header(Section::ClimateModel, "CLIMATE MODEL");
    b.text(kDim, "climate mesh   %zu cells (depth %d), converged in %d years", m.cell_count(), m.mesh_depth(),
           m.spinup_years());
    b.text(kDim, "heat storage (all rebuild the climate):");
    b.param("ocean depth", 5, 200, 5, in_climate, &C::mixed_layer_depth_m, fixed("%.0f m mixed layer"));
    b.param("land heat", 0.1, 10, 0.1, in_climate, &C::land_heat_capacity_m, fixed("%.1f m of water"));
    b.param("coast mixing", 0, 30, 0.5, in_climate, &C::coast_exchange_wm2k, fixed("%.1f W/m2/K"));
    b.text(kDim, "sea ice:");
    b.param("sea freezing", -4, 0, 0.1, in_climate, &C::sea_freezing_c, fixed("%.1f C"));
    b.param("ice conduct.", 0.5, 5, 0.1, in_climate, &C::sea_ice_conductivity_wmk, fixed("%.1f W/m/K"));
    // Thin ice must stay below the thickest: each drags the other along.
    const climate::ClimateParams& cp = view.settings.config.climate;
    b.slider({"thin ice", 0.1, 5, 0.1, cp.thin_ice_m, false, fixed("%.1f m (leads)"), [](ViewSettings& n, double v) {
                  n.config.climate.thin_ice_m = v;
                  n.config.climate.sea_ice_max_m = std::max(n.config.climate.sea_ice_max_m, 2.0 * v);
              }});
    b.param("ice brightens", 0.05, 3, 0.05, in_climate, &C::sea_ice_albedo_thickness_m, fixed("%.2f m thick"));
    b.slider({"max sea ice", 2, 100, 1, cp.sea_ice_max_m, false, fixed("%.0f m"), [](ViewSettings& n, double v) {
                  n.config.climate.sea_ice_max_m = v;
                  n.config.climate.thin_ice_m = std::min(n.config.climate.thin_ice_m, 0.5 * v);
              }});
    b.text(kDim, "numerics:");
    b.param("climate mesh", 2, 8, 1, in_climate, &C::grid_depth, fixed("depth %.0f"));
    b.param("steps/year", 16, 384, 8, in_climate, &C::steps_per_year, fixed("%.0f"));
}

/// Ice ages: the run shown, the glacial mass balance and the orbital
/// cycles that drive it.
void add_ice_age_rows(PanelBuilder& b, const PanelView& view) {
    const surface::GlacialParams& gp = view.settings.config.glacial;
    b.header(Section::IceAge, "ICE AGE");
    // One climate per glacial step; going forward continues the previous
    // run, going back starts again.
    b.param("ice age", 0, 120, std::max(0.1, gp.step_years / 1000.0), in_view, &ViewSettings::glacial_kyr,
            [](double v) { return v > 0.0 ? fmt("%.0f kyr of orbital cycles", v) : std::string("off"); });
    if (const surface::Glaciation* g = view.scene.models.glaciation.get()) {
        const star::StarSystemParams& o = g->star().params();
        b.text(kDim, "orbit then     obliquity %.2f deg, e %.3f, axis %.0f deg", o.obliquity_deg, o.eccentricity,
               o.axis_azimuth_deg);
        b.text(kDim, "ice sheets     %.1f%% of the surface, sea level %+.0f m", 100.0 * g->ice_sheet_area(),
               g->sea_level_change_m());
        // The sea moves in whole shells: where the coast actually is.
        b.text(kDim, "coast          %.2f km (%+.0f m)", view.scene.models.planet->sea_level_km(),
               1000.0 * (view.scene.models.planet->sea_level_km() - g->planet()->sea_level_km()));
        // The range over the run: how deep the ice age went.
        double lo = 0.0;
        for (const surface::Glaciation::Record& r : g->history()) lo = std::min(lo, r.sea_level_change_m);
        b.text(kDim, "lowest sea     %+.0f m in %.0f kyr", lo, g->years() / 1000.0);
    } else {
        b.text(kDim, "               (off: the sliders below apply once it runs)");
    }
    // Ice sheets and orbital cycles: the ice age runs again from the start.
    using G = surface::GlacialParams;
    b.text(kDim, "ice sheets (the run starts again):");
    b.labelled("snow from");
    b.sw(Toggle::IceSnow, gp.snowfall_from_precipitation, "formula", 0, false, kSwitchX, "rain model");
    if (!gp.snowfall_from_precipitation) {
        b.param("snowfall", 0, 2, 0.05, in_glacial, &G::snowfall_m_per_year, fixed("%.2f m ice/yr at 0 C"));
        b.param("snow per K", 0, 0.15, 0.005, in_glacial, &G::snowfall_per_k, fixed("%.1f%% per K", 100.0));
    }
    b.param("glacial step", 100, 5000, 100, in_glacial, &G::step_years, fixed("%.0f years per climate"));
    b.param("thickest ice", 500, 5000, 100, in_glacial, &G::max_ice_m, fixed("%.0f m"));
    b.param("ice flow", 0, 1, 0.01, in_glacial, &G::ice_flow_per_kyr, fixed("%.0f%% of a step per kyr", 100.0));
    using O = star::OrbitalCycleParams;
    b.text(kDim, "orbital cycles:");
    b.param("precession", 0, 60, 1, in_cycles, &O::precession_kyr,
            [](double v) { return v > 0.0 ? fmt("%.0f kyr per turn", v) : std::string("off"); });
    b.param("obliquity +-", 0, 5, 0.1, in_cycles, &O::obliquity_amplitude_deg, fixed("%.1f deg"));
    b.param("obliq. period", 10, 120, 1, in_cycles, &O::obliquity_kyr, fixed("%.0f kyr"));
    b.param("eccentric. +-", 0, 0.06, 0.002, in_cycles, &O::eccentricity_amplitude, fixed("%.3f"));
    b.param("ecc. period", 20, 400, 10, in_cycles, &O::eccentricity_kyr, fixed("%.0f kyr"));
}

/// Winds, rain and clouds: what they give now and over the year, and
/// the sliders of the moisture model and of the clouds' looks.
void add_weather_rows(PanelBuilder& b, const PanelView& view, const climate::ClimateMap& m,
                      const climate::Precipitation& pr) {
    b.header(Section::Weather, "WEATHER");
    b.sw(Toggle::Clouds, view.display.clouds, view.display.clouds ? "clouds shown" : "clouds hidden", 0, false, kSwitchX);
    b.sw(Toggle::Rain, view.display.rain, view.display.rain ? "rain shown" : "rain hidden");
    if ((view.display.clouds || view.display.rain) && !clouds_fit(view.settings)) b.text(kDim, "clouds, rain   (not over a cut or exploded planet)");
    b.text(kDim, "rain           %.2f m/yr (land %.2f, sea %.2f)", pr.global_precipitation_m(),
           pr.land_precipitation_m(), pr.sea_precipitation_m());
    b.text(kDim, "rain belt      thermal equator at %+.1f deg now",
           pr.thermal_equator(pr.sample_at(view.time_days)) * kRadToDeg);
    b.text(kDim, "Hadley cells   to %.0f deg from it (spin-adjusted)", pr.hadley_edge_deg());
    double cover = 0.0;
    const std::vector<double> field = pr.cloud_cover().field(view.time_days);
    for (const MeshCellIndex i : m.cells()) cover += m.cell_area(i) * field[i];
    b.text(kDim, "clouds         %.0f%% of the sky now, %.0f%% over the year", 100.0 * cover,
           100.0 * pr.global_cloud_cover());
    const auto& genera = view.scene.cloud_layer.genera;
    const std::uint32_t cloudy = std::accumulate(genera.begin(), genera.end(), 0u);
    if (view.display.clouds && cloudy > 0) {
        // The most common genera of the clouds shown, two rows of four.
        std::array<std::size_t, clouds::kCloudGenusCount> order{};
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t c) { return genera[a] > genera[c]; });
        std::string row;
        int listed = 0;
        for (const std::size_t g : order) {
            if (genera[g] == 0 || listed == 8) break;
            char item[16];
            std::snprintf(item, sizeof item, "%s %.0f%%  ", clouds::abbreviation(static_cast<clouds::CloudGenus>(g)),
                          100.0 * genera[g] / cloudy);
            row += item;
            if (++listed % 4 == 0) {
                b.text(kDim, "%s%s", listed == 4 ? "cloud kinds    " : "               ", row.c_str());
                row.clear();
            }
        }
        if (!row.empty()) b.text(kDim, "%s%s", listed <= 4 ? "cloud kinds    " : "               ", row.c_str());
    }
    if (m.has_clouds()) {
        b.text(kDim, "cloud effect   shade %+.1f, greenhouse %+.1f W/m2", -m.cloud_shade_wm2(),
               m.cloud_greenhouse_wm2());
    }
    if (view.weather_held) {
        b.text(kDim, "               (cloud pattern held still: time too fast)");
    }
    // Winds, rain and clouds rebuild the climate (it is solved under its
    // clouds); the looks of the clouds only redraw them.
    using P = climate::PrecipitationParams;
    b.text(kDim, "winds and rain (rebuild the climate):");
    b.param("Hadley edge", 15, 60, 1, in_rain, &P::hadley_edge_deg, fixed("%.0f deg (desert belts)"));
    b.param("belt shift", 0, 1, 0.05, in_rain, &P::belt_shift, fixed("%.2f of the seasons' (less = more deserts)"));
    b.param("wind", 2, 20, 0.5, in_rain, &P::wind_speed_ms, fixed("%.1f m/s"));
    b.param("monsoon", 0, 0.15, 0.005, in_rain, &P::thermal_pressure_per_k, fixed("%.3f per K"));
    b.param("condensation", 0.5, 1, 0.01, in_rain, &P::condensation_humidity, fixed("at %.0f%% humidity", 100.0));
    b.param("rain from", 0.05, 1, 0.05, in_rain, &P::autoconversion_mm, fixed("%.2f mm cloud water"));
    b.param("cloud feedback", 0, 3, 1, in_rain, &P::feedback_passes,
            [](double v) { return v > 0.0 ? fmt("%.0f pass", v) + (v > 1.0 ? "es" : "") : std::string("off"); });
    using K = clouds::CloudParams;
    b.text(kDim, "looks of the clouds:");
    b.param("cloud size", 500, 6000, 100, in_clouds, &K::scale_km, fixed("%.0f km"));
    b.param("cloud detail", 1, 12, 1, in_clouds, &K::octaves,
            [](double v) { return fmt("%.0f octave", v) + (v > 1.0 ? "s" : "") + " of noise"; });
    b.param("cloud life", 6, 240, 6, in_clouds, &K::lifetime_hours, fixed("%.0f hours"));
    b.param("cloud edges", 0.05, 1, 0.05, in_clouds, &K::softness,
            [](double v) { return fmt("%.2f", v) + (v < 0.2 ? " (sharp)" : v > 0.6 ? " (soft)" : ""); });
    b.param("cloud water", 0.05, 1, 0.05, in_clouds, &K::water_content_g_m3, fixed("%.2f g/m3 (thinner = taller)"));
    b.param("cloud base", 0, 5, 0.25, in_clouds, &K::lowest_base_km, fixed("from %.2f km over the land around"));
    b.param("base relief", 0, 2, 0.1, in_clouds, &K::base_relief_km, fixed("bases up to %.1f km apart"));
    b.param("single clouds", 0, 1500, 50, in_clouds, &K::cloud_km, fixed("%.0f km (0 = whole systems)"));
    b.param("tropopause", 4, 20, 0.5, in_clouds, &K::tropopause_km, fixed("%.1f km over the sea"));
    b.param("high clouds", 0, 4, 0.25, in_clouds, &K::high_depth_km, fixed("%.2f km deep (0 = none)"));
    b.param("cloud climate", 0, 1, 0.05, in_clouds, &K::genus_feedback, fixed("%.2f of their own effect on the climate"));
    b.param("rain shown", 0, 50, 1, in_clouds, &K::rain_from_mm_day, fixed("from %.0f mm/day"));
    b.param("storms", 0, 40, 1, in_clouds, &K::storms, fixed("%.0f per hemisphere"));
    b.param("storm size", 200, 3000, 100, in_clouds, &K::storm_radius_km, fixed("%.0f km to the top winds"));
    b.param("storm wind", 0, 50, 1, in_clouds, &K::storm_wind_ms, fixed("%.0f m/s"));
    b.param("storm life", 1, 20, 0.5, in_clouds, &K::storm_days, fixed("%.1f days"));
    b.param("storm air", 0, 48, 1, in_clouds, &K::storm_air_hours,
            [](double v) { return v > 0.0 ? fmt("from %.0f hours away", v) : std::string("no warm or cold air"); });

    // The rest of the moisture model: every slider rebuilds the climate.
    b.header(Section::RainModel, "RAIN MODEL");
    b.text(kDim, "evaporation    %.2f m/yr, %d snapshots a year", pr.global_evaporation_m(), pr.samples_per_year());
    b.text(kDim, "winds (all rebuild the climate):");
    b.param("wind turn", 0, 90, 1, in_rain, &P::max_deflection_deg, fixed("%.0f deg by the spin"));
    b.param("cloud wind", 0, 6, 0.1, in_rain, &P::cloud_wind_scale, fixed("%.1f x surface wind"));
    b.param("jet streams", 0, 3, 0.1, in_rain, &P::thermal_wind, fixed("%.1f x thermal wind"));
    b.param("mixing", 0, 1e7, 1e5, in_rain, &P::mixing_m2_per_s, fixed("%.1f million m2/s", 1e-6));
    b.text(kDim, "vapour:");
    b.param("vapour at 0 C", 2, 30, 0.5, in_rain, &P::vapor_at_0c_mm, fixed("%.1f mm saturated"));
    b.param("vapour per K", 0, 0.12, 0.005, in_rain, &P::vapor_per_k, fixed("%.1f%% per K", 100.0));
    b.param("sea evap.", 0.5, 20, 0.5, in_rain, &P::evaporation_days, fixed("%.1f days to saturate"));
    b.param("soil water", 10, 500, 10, in_rain, &P::soil_capacity_mm, fixed("%.0f mm"));
    b.text(kDim, "clouds and rain:");
    b.param("lifted layer", 0, 3, 0.1, in_rain, &P::boundary_layer_km, fixed("%.1f km"));
    b.param("cloud decay", 1, 72, 1, in_rain, &P::cloud_dissipation_hours, fixed("%.0f hours in dry air"));
    b.param("rain time", 0.5, 24, 0.5, in_rain, &P::precipitation_hours, fixed("%.1f hours"));
    b.param("cloud cover", 0.05, 2, 0.05, in_rain, &P::cloud_cover_mm, fixed("%.2f mm hides 63%%"));
    b.text(kDim, "snow (also of the rivers and the ice sheets):");
    b.param("snow below", -5, 5, 0.5, in_snow, &climate::SnowParams::snow_temperature_c, fixed("%.1f C"));
    b.param("melt", 0, 10, 0.5, in_snow, &climate::SnowParams::melt_mm_per_degree_day, fixed("%.1f mm/day per K"));
    b.text(kDim, "model:");
    b.param("rain spin-up", 1, 10, 1, in_rain, &P::spinup_years,
            [](double v) { return fmt("%.0f year", v) + (v > 1.0 ? "s" : ""); });
}

/// Rivers and lakes: what they carry and the sliders of the river model.
void add_river_rows(PanelBuilder& b, const PanelView& view, const surface::Rivers& rv) {
    b.header(Section::Rivers, "RIVERS");
    const bool shown = view.settings.show_rivers;
    b.sw(Toggle::Rivers, shown, shown ? "shown" : "hidden", 0, false, kSwitchX);
    if (shown && view.settings.depth < kRiverMinDepth) b.text(kDim, "               (from depth n %d)", kRiverMinDepth);
    b.text(kDim, "network        %zu river and %zu lake columns", rv.river_columns(), rv.lake_columns());
    b.text(kDim, "least flow     %.0f m3/s at this depth", rv.min_discharge_m3s());
    b.text(kDim, "to the sea     %.0f thousand m3/s, %.0f%% of the land", rv.discharge_to_sea_m3s() / 1000.0,
           100.0 * rv.exorheic_land_share());
    b.text(kDim, "largest        %.0f thousand m3/s", rv.max_discharge_m3s() / 1000.0);
    // Only the rivers are rebuilt (the climate is kept).
    using W = surface::RiverParams;
    b.param("rivers from", 100, 5000, 100, in_rivers, &W::river_min_discharge_m3s, fixed("%.0f m3/s at n 12"));
    b.param("basin width", 1, 6, 0.25, in_rivers, &W::river_min_basin_width, [](double v) {
        return v <= 1.0 ? std::string("any") : fmt("from %.2f columns", v);
    });
    b.param("evaporation", 0.05, 0.5, 0.01, in_rivers, &W::pet_mm_per_day_per_k, fixed("%.2f mm/day per K"));
    b.param("Budyko w", 1.5, 5, 0.1, in_rivers, &W::budyko_omega, [](double v) {
        return fmt("%.1f", v) + (v > 3.5 ? " (thirsty land)" : v < 2.0 ? " (wet land)" : "");
    });
    b.param("baseflow", 0, 1, 0.05, in_rivers, &W::baseflow_share, fixed("%.0f%% of runoff", 100.0));
    b.param("lakes from", 0, 500, 10, in_rivers, &W::lake_min_depth_m, fixed("%.0f m deep"));
    b.param("lake evap.", 0, 3, 0.1, in_rivers, &W::lake_evaporation_scale, fixed("%.1f x potential"));
}

/// The air and the clouds as the surface camera sees them.
void add_surface_rows(PanelBuilder& b, const PanelView& view) {
    const DisplayOptions& d = view.display;
    b.header(Section::Surface, "SURFACE CAMERA");
    b.text(kDim, d.star_light ? "the air and the clouds, seen from the surface:"
                              : "there is no air with the camera's light");
    b.slider(display_slider("haze", 0, 10, 0.25, d.air.haze,
                            [](double v) { return v > 0.0 ? fmt("%.2f (higher = thicker)", v) : std::string("none"); },
                            [](DisplayOptions& n, double v) { n.air.haze = v; }));
    b.slider(display_slider("sky light", 0, 3, 0.1, d.air.skylight, fixed("%.1f x, in the shadows"),
                            [](DisplayOptions& n, double v) { n.air.skylight = v; }));
    b.slider(display_slider("sunset glow", 0, 2, 0.1, d.air.sunset, fixed("%.1f x"),
                            [](DisplayOptions& n, double v) { n.air.sunset = v; }));
    b.slider(display_slider("twilight", 1, 25, 1, d.air.twilight_deg, fixed("dark at %.0f deg under"),
                            [](DisplayOptions& n, double v) { n.air.twilight_deg = v; }));
    b.slider(display_slider("cloud density", 1, 15, 0.5, d.surface_cloud_density, fixed("%.1f x that from orbit"),
                            [](DisplayOptions& n, double v) { n.surface_cloud_density = v; }));
}

}  // namespace sphorex::viewer::rows
