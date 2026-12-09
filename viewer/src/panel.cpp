// The status panel of ViewerApp: its sliders, switches and section rows.
#include "viewer_app.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>

namespace sphorex::viewer {

void ViewerApp::toggle(Toggle id, int arg) {
    ViewSettings next = settings_;
    switch (id) {
        case Toggle::RadialMode:
            next.radial_mode = next.radial_mode == RadialMode::Linear ? RadialMode::ConstantVolume : RadialMode::Linear;
            apply(next, std::string("radial mode: ") + to_string(next.radial_mode));
            break;
        case Toggle::Edges: show_edges_ = !show_edges_; break;
        case Toggle::Faces: show_faces_ = !show_faces_; break;
        case Toggle::Axes: show_axes_ = !show_axes_; break;
        case Toggle::Octant: {
            next.octant_mask = static_cast<std::uint8_t>(next.octant_mask ^ (1u << arg));
            char text[64];
            std::snprintf(text, sizeof text, "octant %d %s", arg + 1, ((next.octant_mask >> arg) & 1u) ? "shown" : "hidden");
            apply(next, text);
            break;
        }
        case Toggle::AllOctants:
            next.octant_mask = next.octant_mask == 0xFF ? 0x00 : 0xFF;
            apply(next, next.octant_mask ? "all octants shown" : "all octants hidden");
            break;
        case Toggle::Planet:
            if (next.planet) {
                next = saved_grid_;
                next.planet = false;
                apply(next, "planet off");
            } else {
                saved_grid_ = next;
                next.planet = true;
                apply_planet_grid_defaults(next);
                apply(next, "planet on");
            }
            break;
        case Toggle::SeaMode:
            if (!scene_.planet) break;
            // Switch mode keeping the current sea where it is.
            if (next.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction) {
                next.config.voxels.sea = procgen::SeaLevel::at_elevation(scene_.planet->sea_level_km());
                apply(next, "sea level by elevation (km)");
            } else {
                next.config.voxels.sea = procgen::SeaLevel::ocean_fraction(scene_.planet->ocean_fraction());
                apply(next, "sea level by ocean fraction");
            }
            break;
        case Toggle::Water:
            next.show_water = !next.show_water;
            apply(next, next.show_water ? "water shown" : "water hidden");
            break;
        case Toggle::Clouds:
            show_clouds_ = !show_clouds_;
            notify(show_clouds_ ? "clouds shown" : "clouds hidden");
            break;
        case Toggle::Rivers:
            show_rivers_ = !show_rivers_;
            notify(show_rivers_ ? "rivers shown" : "rivers hidden");
            break;
        case Toggle::IceSnow:
            next.config.glacial.snowfall_from_precipitation = !next.config.glacial.snowfall_from_precipitation;
            apply(next, next.config.glacial.snowfall_from_precipitation ? "ice age snow from the rain model"
                                                                        : "ice age snow from the formula");
            break;
        case Toggle::StarRandom: {
            procgen::StarSystemParams& star = next.config.star_system;
            if (star.random) {
                // Keep the orbit and spin the seed gave, now as set values.
                const procgen::StarSystemParams drawn =
                    procgen::resolve_star_system(star, next.config.tectonics.seed);
                star = drawn;
                star.max_eccentricity = next.config.star_system.max_eccentricity;
                star.max_obliquity_deg = next.config.star_system.max_obliquity_deg;
                star.random = false;
                apply(next, "orbit and spin set by hand (kept as the seed drew them)");
            } else {
                star.random = true;
                apply(next, "orbit and spin drawn from the seed");
            }
            break;
        }
        case Toggle::StarLight:
            star_light_ = !star_light_;
            notify(star_light_ ? "lit by the star" : "lit from the camera");
            break;
        case Toggle::DailyMean:
            daily_mean_ = !daily_mean_;
            notify(daily_mean_ ? "starlight averaged over each day" : "instantaneous starlight");
            break;
    }
}

void ViewerApp::toggle_section(Section id) {
    const auto i = static_cast<std::size_t>(id);
    section_open_[i] = !section_open_[i];
    std::erase(opened_, id);
    if (section_open_[i]) opened_.push_back(id);
    fit_panel();
}

void ViewerApp::fit_panel() {
    const std::vector<Slider> list = sliders();
    while (opened_.size() > 1) {
        const std::size_t rows = build_panel(list).rows.size();
        const int bottom = kPanelY + static_cast<int>(rows) * kLineHeight + 16;
        if (bottom <= GetScreenHeight() - 10) return;
        section_open_[static_cast<std::size_t>(opened_.front())] = false;
        opened_.erase(opened_.begin());
    }
}

std::string ViewerApp::fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

std::function<std::string(double)> ViewerApp::fixed(const char* format, double scale) {
    return [format, scale](double v) { return fmt(format, v * scale); };
}

template <typename Group, typename Struct, typename Value>
ViewerApp::Slider ViewerApp::field_slider(const ViewSettings& settings, std::string label, double lo, double hi,
                                          double step, Group group, Value Struct::*field,
                                          std::function<std::string(double)> format) {
    return {std::move(label), lo, hi, step, static_cast<double>(group(settings).*field), false, std::move(format),
            [group, field](ViewSettings& n, double v) { group(n).*field = static_cast<Value>(v); }};
}

std::vector<ViewerApp::Slider> ViewerApp::sliders() const {
    const ViewSettings& s = settings_;
    std::vector<Slider> out;
    // Adds a field slider; returns it, to make it live for instance.
    auto param = [&](std::string label, double lo, double hi, double step, auto group, auto field,
                     std::function<std::string(double)> format) -> Slider& {
        out.push_back(field_slider(s, std::move(label), lo, hi, step, group, field, std::move(format)));
        return out.back();
    };
    const auto integer = fixed("%.0f");
    const auto view = [](auto& n) -> auto& { return n; };
    using V = ViewSettings;

    out.push_back({"zoom", 0, 100, 0.5, camera_.zoom_percent(), true,
                   [](double v) {
                       OrbitCamera c;
                       c.set_zoom_percent(v);
                       return fmt("%.0f%%", v) + fmt("  (distance %.2f)", static_cast<double>(c.distance));
                   },
                   [](ViewSettings&, double) {}, Slider::Target::Zoom});
    param("depth n", 0, kMaxDepth, 1, view, &V::depth, integer);
    param("shells M", 1, double(kMaxShells), 1, view, &V::num_shells, integer);
    param(s.planet ? "relief r_min" : "r_min", s.planet ? 0.3 : 0.0, 0.95, 0.01, view, &V::r_min, fixed("%.2f"));
    param("tessellation", 1, 8, 1, view, &V::tessellation, integer);
    param("explode", 0, 3, 0.05, view, &V::explode, fixed("%.2f")).live = true;
    param("shrink", 0.05, 1, 0.05, view, &V::shrink, fixed("%.2f")).live = true;
    param("shell filter", -1, double(s.num_shells) - 1, 1, view, &V::shell_filter,
          [](double v) { return v < 0 ? std::string("all") : "only " + fmt("%.0f", v); })
        .live = true;
    if (!s.planet || !scene_.planet) return out;

    // Captured by value: applying a slider replaces scene_.
    const std::shared_ptr<const procgen::VoxelPlanet> pp = scene_.planet;
    const procgen::VoxelPlanet& planet = *pp;
    const procgen::TectonicParams& t = s.config.tectonics;
    const auto tectonics = [](auto& n) -> auto& { return n.config.tectonics; };
    using T = procgen::TectonicParams;
    param("seed", 1, std::max(1000.0, double(t.seed)), 1, tectonics, &T::seed, integer);
    param("plates", 2, std::max(64.0, double(t.plate_count)), 1, tectonics, &T::plate_count, integer);
    param("continental", 0, 1, 0.01, tectonics, &T::continental_fraction, [pp](double v) {
        return fmt("%.0f%%", v * 100.0) + fmt(" (got %.0f%%)", pp->continental_fraction() * 100.0);
    });
    // The sea moves in whole shells and keeps the terrain (cheap: live).
    const std::uint32_t shells = planet.grid().layers().num_shells();
    const bool by_fraction = s.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction;
    out.push_back({by_fraction ? "sea (ocean %)" : "sea (km)", 0, double(shells), 1, double(planet.sea_shells()),
                   true,
                   [pp](double v) {
                       const auto k = static_cast<std::uint32_t>(v);
                       return fmt("%.2f km", pp->elevation_of(pp->grid().layers().boundary(k))) +
                              fmt("  ocean %.0f%%", pp->flooded_fraction(k) * 100.0);
                   },
                   [pp, by_fraction](ViewSettings& n, double v) {
                       const auto k = static_cast<std::uint32_t>(v);
                       n.config.voxels.sea =
                           by_fraction ? procgen::SeaLevel::ocean_fraction(pp->flooded_fraction(k))
                                       : procgen::SeaLevel::at_elevation(
                                             pp->elevation_of(pp->grid().layers().boundary(k)));
                   }});
    param("equalization", 0, 1, 0.05, [](auto& n) -> auto& { return n.config.voxels; },
          &procgen::VoxelPlanetParams::equalization, fixed("%.2f"));

    // Tectonics: the plates, their motion and the noise on the boundaries
    // and the terrain; the terrain (and the climate) is rebuilt.
    param("plate sizes", 0, 1, 0.05, tectonics, &T::plate_size_variation, fixed("%.2f (0 = alike)"));
    param("plate spread", 1, 32, 1, tectonics, &T::plate_center_candidates, integer);
    param("radius", 1000, 20000, 100, tectonics, &T::planet_radius_km, fixed("%.0f km"));
    param("area samples", 1000, 100000, 1000, tectonics, &T::area_samples, integer);
    // The speeds keep min <= max: moving one past the other drags it along.
    out.push_back({"slowest plate", 0, 2, 0.05, t.min_plate_speed, false, fixed("%.2f"),
                   [](ViewSettings& n, double v) {
                       n.config.tectonics.min_plate_speed = v;
                       n.config.tectonics.max_plate_speed = std::max(n.config.tectonics.max_plate_speed, v);
                   }});
    out.push_back({"fastest plate", 0, 2, 0.05, t.max_plate_speed, false, fixed("%.2f"),
                   [](ViewSettings& n, double v) {
                       n.config.tectonics.max_plate_speed = v;
                       n.config.tectonics.min_plate_speed = std::min(n.config.tectonics.min_plate_speed, v);
                   }});
    param("relief speed", 0.1, 3, 0.05, tectonics, &T::reference_rate, fixed("%.2f gives full relief"));
    param("speed effect", 0, 1, 0.05, tectonics, &T::speed_influence, fixed("%.2f (0 = none)"));
    param("transform at", 0, 2, 0.05, tectonics, &T::transform_ratio, fixed("%.2f normal/shear"));
    param("boundary warp", 0, 0.5, 0.01, tectonics, &T::boundary_warp, fixed("%.2f radius"));
    param("warp freq.", 0.5, 8, 0.1, tectonics, &T::boundary_warp_frequency, fixed("%.1f"));
    param("warp octaves", 1, 8, 1, tectonics, &T::boundary_warp_octaves, integer);
    param("feature var.", 0, 1, 0.05, tectonics, &T::feature_variability, fixed("%.2f"));
    param("feature freq.", 0.5, 12, 0.5, tectonics, &T::feature_frequency, fixed("%.1f"));
    param("feature oct.", 1, 8, 1, tectonics, &T::feature_octaves, integer);
    param("roughness", 0, 1, 0.05, tectonics, &T::roughness_km, fixed("%.2f km"));
    param("rough. freq.", 1, 32, 0.5, tectonics, &T::roughness_frequency, fixed("%.1f"));
    param("rough. oct.", 1, 8, 1, tectonics, &T::roughness_octaves, integer);

    // Relief: every feature's shape; the terrain (and the climate) is rebuilt.
    const auto relief = [](auto& n) -> auto& { return n.config.tectonics.relief; };
    using R = procgen::ReliefParams;
    param("continents", -1, 3, 0.1, relief, &R::continental_elevation_km, fixed("%+.1f km"));
    param("ocean floor", -8, -1, 0.1, relief, &R::oceanic_elevation_km, fixed("%+.1f km"));
    param("shelf width", 50, 1000, 25, relief, &R::margin_width_km, fixed("%.0f km"));
    param("land swell", 0, 4, 0.1, relief, &R::continental_variation_km, fixed("+-%.1f km"));
    param("floor swell", 0, 5, 0.1, relief, &R::oceanic_variation_km, fixed("+-%.1f km"));
    param("swell freq.", 0.5, 6, 0.1, relief, &R::base_variation_frequency, fixed("%.1f (higher = smaller)"));
    param("swell octaves", 1, 8, 1, relief, &R::base_variation_octaves, integer);
    param("collision", 0, 10, 0.1, relief, &R::collision_height_km, fixed("%.1f km high"));
    param("collision w.", 50, 1000, 25, relief, &R::collision_width_km, fixed("%.0f km"));
    param("trench", 0, 10, 0.1, relief, &R::trench_depth_km, fixed("%.1f km deep"));
    param("trench offset", 0, 300, 10, relief, &R::trench_offset_km, fixed("%.0f km"));
    param("trench w.", 20, 400, 10, relief, &R::trench_width_km, fixed("%.0f km"));
    param("volcanic arc", 0, 8, 0.1, relief, &R::volcanic_arc_height_km, fixed("%.1f km high"));
    param("v. arc offset", 0, 600, 10, relief, &R::volcanic_arc_offset_km, fixed("%.0f km inland"));
    param("v. arc w.", 20, 500, 10, relief, &R::volcanic_arc_width_km, fixed("%.0f km"));
    param("island arc", 0, 8, 0.1, relief, &R::island_arc_height_km, fixed("%.1f km high"));
    param("i. arc offset", 0, 500, 10, relief, &R::island_arc_offset_km, fixed("%.0f km"));
    param("i. arc w.", 20, 400, 10, relief, &R::island_arc_width_km, fixed("%.0f km"));
    param("ridge", 0, 5, 0.1, relief, &R::ridge_height_km, fixed("%.1f km high"));
    param("ridge w.", 100, 3000, 50, relief, &R::ridge_width_km, fixed("%.0f km"));
    param("rift", 0, 5, 0.1, relief, &R::rift_depth_km, fixed("%.1f km deep"));
    param("rift w.", 20, 400, 10, relief, &R::rift_width_km, fixed("%.0f km"));
    param("rift shoulder", 0, 3, 0.1, relief, &R::rift_shoulder_height_km, fixed("%.1f km high"));
    param("shoulder off.", 20, 500, 10, relief, &R::rift_shoulder_offset_km, fixed("%.0f km"));
    param("transform", 0, 2, 0.05, relief, &R::transform_height_km, fixed("%.2f km high"));
    param("transform w.", 10, 300, 10, relief, &R::transform_width_km, fixed("%.0f km"));

    // Star, orbit and spin: the climate is rebuilt, the terrain is kept.
    const auto star = [](auto& n) -> auto& { return n.config.star_system; };
    using S = procgen::StarSystemParams;
    param("star mass", 0.1, 3, 0.05, star, &S::star_mass_solar, fixed("%.2f solar masses"));
    param("distance", 0.3, 3, 0.01, star, &S::semi_major_axis_au, fixed("%.2f AU"));
    param("day length", 2, 240, 0.5, star, &S::sidereal_day_hours, fixed("%.1f h sidereal"));
    param("max eccentric.", 0, 0.5, 0.01, star, &S::max_eccentricity, fixed("%.2f (random up to)"));
    param("max obliquity", 0, 90, 1, star, &S::max_obliquity_deg, fixed("%.0f deg (random up to)"));
    param("eccentricity", 0, 0.6, 0.005, star, &S::eccentricity, fixed("%.3f"));
    param("periapsis", 0, 359, 1, star, &S::periapsis_longitude_deg, fixed("%.0f deg"));
    param("start anomaly", 0, 359, 1, star, &S::mean_anomaly_deg, fixed("%.0f deg (0 = periapsis)"));
    param("obliquity", 0, 180, 0.5, star, &S::obliquity_deg,
          [](double v) { return fmt("%.1f deg", v) + (v > 90.0 ? " (retrograde)" : ""); });
    param("axis azimuth", 0, 359, 1, star, &S::axis_azimuth_deg, fixed("%.0f deg from periapsis"));
    param("rotation", 0, 359, 1, star, &S::rotation_deg, fixed("%.0f deg at t = 0"));
    param("luminosity", 0.5, 1.6, 0.01, star, &S::star_luminosity_solar, fixed("%.2f solar"));

    // Climate: every slider rebuilds it (not the terrain).
    const procgen::ClimateParams& cp = s.config.climate;
    const auto climate = [](auto& n) -> auto& { return n.config.climate; };
    using C = procgen::ClimateParams;
    param("greenhouse", 150, 230, 1, climate, &C::olr_a_wm2, [](double v) {
        const double usual = procgen::ClimateParams{}.olr_a_wm2;
        return fmt("A %.0f W/m2", v) + (v < usual ? " (stronger)" : v > usual ? " (weaker)" : "");
    });
    param("start temp", -60, 40, 5, climate, &C::initial_temperature_c,
          [](double v) { return fmt("%.0f C", v) + (v < -20 ? " (snowball branch)" : ""); });
    param("IR per K", 1, 4, 0.05, climate, &C::olr_b_wm2k, fixed("B %.2f W/m2/K"));
    param("heat transport", 0, 1.5, 0.02, climate, &C::diffusion_wm2k, fixed("D %.2f W/m2/K"));
    param("cloud ref.", 0, 1, 0.01, climate, &C::cloud_reference_cover, fixed("%.2f (in albedos)"));
    param("cloud shade", 0, 0.9, 0.05, climate, &C::cloud_albedo, fixed("%.2f of the light"));
    param("cloud warming", 0, 100, 1, climate, &C::cloud_greenhouse_wm2, fixed("%.0f W/m2 full deck"));
    param("albedo sea", 0, 1, 0.01, climate, &C::albedo_ocean, fixed("%.2f"));
    param("albedo land", 0, 1, 0.01, climate, &C::albedo_land, fixed("%.2f"));
    param("albedo ice", 0, 1, 0.01, climate, &C::albedo_ice, fixed("%.2f"));
    param("ice below", -30, 5, 0.5, climate, &C::ice_temperature_c, fixed("%.1f C"));
    param("ice blend", 0.2, 10, 0.1, climate, &C::ice_transition_k, fixed("%.1f K wide"));
    param("lapse rate", 0, 10, 0.1, climate, &C::lapse_rate_k_per_km, fixed("%.1f K/km"));
    param("ocean depth", 5, 200, 5, climate, &C::mixed_layer_depth_m, fixed("%.0f m mixed layer"));
    param("land heat", 0.1, 10, 0.1, climate, &C::land_heat_capacity_m, fixed("%.1f m of water"));
    param("coast mixing", 0, 30, 0.5, climate, &C::coast_exchange_wm2k, fixed("%.1f W/m2/K"));
    param("sea freezing", -4, 0, 0.1, climate, &C::sea_freezing_c, fixed("%.1f C"));
    param("ice conduct.", 0.5, 5, 0.1, climate, &C::sea_ice_conductivity_wmk, fixed("%.1f W/m/K"));
    param("ice brightens", 0.05, 3, 0.05, climate, &C::sea_ice_albedo_thickness_m, fixed("%.2f m thick"));
    // Thin ice must stay below the thickest: each drags the other along.
    out.push_back({"thin ice", 0.1, 5, 0.1, cp.thin_ice_m, false, fixed("%.1f m (leads)"),
                   [](ViewSettings& n, double v) {
                       n.config.climate.thin_ice_m = v;
                       n.config.climate.sea_ice_max_m = std::max(n.config.climate.sea_ice_max_m, 2.0 * v);
                   }});
    out.push_back({"max sea ice", 2, 100, 1, cp.sea_ice_max_m, false, fixed("%.0f m"),
                   [](ViewSettings& n, double v) {
                       n.config.climate.sea_ice_max_m = v;
                       n.config.climate.thin_ice_m = std::min(n.config.climate.thin_ice_m, 0.5 * v);
                   }});
    param("climate mesh", 2, 8, 1, climate, &C::grid_depth, fixed("depth %.0f"));
    param("steps/year", 16, 384, 8, climate, &C::steps_per_year, integer);
    param("zonal bands", 16, 360, 2, climate, &C::bands, fixed("%.0f (start)"));
    param("max spin-up", 10, 2000, 10, climate, &C::max_spinup_years, fixed("%.0f years"));
    param("tolerance", 0.0002, 0.02, 0.0002, climate, &C::tolerance_k, fixed("%.4f K"));

    // Ice age: one climate per glacial step; going forward continues the
    // previous run, going back starts again.
    const double step_kyr = std::max(0.1, s.config.glacial.step_years / 1000.0);
    param("ice age", 0, 120, step_kyr, view, &V::glacial_kyr,
          [](double v) { return v > 0.0 ? fmt("%.0f kyr of orbital cycles", v) : std::string("off"); });
    // Ice sheets and orbital cycles: the ice age runs again from the start.
    const auto glacial = [](auto& n) -> auto& { return n.config.glacial; };
    using G = procgen::GlacialParams;
    param("glacial step", 100, 5000, 100, glacial, &G::step_years, fixed("%.0f years per climate"));
    param("snowfall", 0, 2, 0.05, glacial, &G::snowfall_m_per_year, fixed("%.2f m ice/yr at 0 C"));
    param("snow per K", 0, 0.15, 0.005, glacial, &G::snowfall_per_k, fixed("%.1f%% per K", 100.0));
    param("ice melt", 0, 0.02, 0.0005, glacial, &G::melt_m_per_degree_day, fixed("%.1f mm/day per K", 1000.0));
    param("thickest ice", 500, 5000, 100, glacial, &G::max_ice_m, fixed("%.0f m"));
    param("ice flow", 0, 1, 0.01, glacial, &G::ice_flow_per_kyr, fixed("%.0f%% of a step per kyr", 100.0));
    const auto cycles = [](auto& n) -> auto& { return n.config.glacial.cycles; };
    using O = procgen::OrbitalCycleParams;
    param("precession", 0, 60, 1, cycles, &O::precession_kyr,
          [](double v) { return v > 0.0 ? fmt("%.0f kyr per turn", v) : std::string("off"); });
    param("obliquity +-", 0, 5, 0.1, cycles, &O::obliquity_amplitude_deg, fixed("%.1f deg"));
    param("obliq. period", 10, 120, 1, cycles, &O::obliquity_kyr, fixed("%.0f kyr"));
    param("eccentric. +-", 0, 0.06, 0.002, cycles, &O::eccentricity_amplitude, fixed("%.3f"));
    param("ecc. period", 20, 400, 10, cycles, &O::eccentricity_kyr, fixed("%.0f kyr"));

    // Weather: winds, rain and clouds rebuild the climate (it is solved
    // under its clouds); the looks of the clouds only redraw them.
    const auto rain = [](auto& n) -> auto& { return n.config.precipitation; };
    using P = procgen::PrecipitationParams;
    param("Hadley edge", 15, 60, 1, rain, &P::hadley_edge_deg, fixed("%.0f deg (desert belts)"));
    param("wind", 2, 20, 0.5, rain, &P::wind_speed_ms, fixed("%.1f m/s"));
    param("monsoon", 0, 0.15, 0.005, rain, &P::thermal_pressure_per_k, fixed("%.3f per K"));
    param("condensation", 0.5, 1, 0.01, rain, &P::condensation_humidity, fixed("at %.0f%% humidity", 100.0));
    param("rain from", 0.05, 1, 0.05, rain, &P::autoconversion_mm, fixed("%.2f mm cloud water"));
    param("cloud feedback", 0, 3, 1, rain, &P::feedback_passes,
          [](double v) { return v > 0.0 ? fmt("%.0f pass", v) + (v > 1.0 ? "es" : "") : std::string("off"); });
    param("wind turn", 0, 90, 1, rain, &P::max_deflection_deg, fixed("%.0f deg by the spin"));
    param("cloud wind", 0, 3, 0.1, rain, &P::cloud_wind_scale, fixed("%.1f x surface wind"));
    param("mixing", 0, 1e7, 1e5, rain, &P::mixing_m2_per_s, fixed("%.1f million m2/s", 1e-6));
    param("vapour at 0 C", 2, 30, 0.5, rain, &P::vapor_at_0c_mm, fixed("%.1f mm saturated"));
    param("vapour per K", 0, 0.12, 0.005, rain, &P::vapor_per_k, fixed("%.1f%% per K", 100.0));
    param("sea evap.", 0.5, 20, 0.5, rain, &P::evaporation_days, fixed("%.1f days to saturate"));
    param("soil water", 10, 500, 10, rain, &P::soil_capacity_mm, fixed("%.0f mm"));
    param("condens. time", 1, 48, 1, rain, &P::condensation_hours, fixed("%.0f hours"));
    param("lifted layer", 0, 3, 0.1, rain, &P::boundary_layer_km, fixed("%.1f km"));
    param("vapour height", 0.5, 6, 0.1, rain, &P::moisture_scale_km, fixed("%.1f km scale"));
    param("cloud decay", 1, 72, 1, rain, &P::cloud_dissipation_hours, fixed("%.0f hours in dry air"));
    param("rain time", 0.5, 24, 0.5, rain, &P::precipitation_hours, fixed("%.1f hours"));
    param("cloud cover", 0.05, 2, 0.05, rain, &P::cloud_cover_mm, fixed("%.2f mm hides 63%%"));
    param("rain radius", 1000, 20000, 100, rain, &P::planet_radius_km, fixed("%.0f km"));
    param("rain spin-up", 1, 10, 1, rain, &P::spinup_years,
          [](double v) { return fmt("%.0f year", v) + (v > 1.0 ? "s" : ""); });
    const auto clouds = [](auto& n) -> auto& { return n.config.clouds; };
    using K = procgen::CloudParams;
    param("cloud size", 500, 6000, 100, clouds, &K::scale_km, fixed("%.0f km"));
    param("cloud detail", 1, 12, 1, clouds, &K::octaves,
          [](double v) { return fmt("%.0f octave", v) + (v > 1.0 ? "s" : "") + " of noise"; });
    param("cloud life", 6, 240, 6, clouds, &K::lifetime_hours, fixed("%.0f hours"));
    param("cloud edges", 0.05, 1, 0.05, clouds, &K::softness,
          [](double v) { return fmt("%.2f", v) + (v < 0.2 ? " (sharp)" : v > 0.6 ? " (soft)" : ""); });

    // Rivers: only the rivers are rebuilt (the climate is kept).
    const auto rivers = [](auto& n) -> auto& { return n.config.rivers; };
    using W = procgen::RiverParams;
    param("rivers from", 100, 5000, 100, rivers, &W::river_min_discharge_m3s, fixed("%.0f m3/s"));
    param("snow below", -5, 5, 0.5, rivers, &W::snow_temperature_c, fixed("%.1f C"));
    param("snowmelt", 0, 10, 0.5, rivers, &W::melt_mm_per_degree_day, fixed("%.1f mm/day per K"));
    param("evaporation", 0.05, 0.5, 0.01, rivers, &W::pet_mm_per_day_per_k, fixed("%.2f mm/day per K"));
    param("Budyko w", 1.5, 5, 0.1, rivers, &W::budyko_omega, [](double v) {
        return fmt("%.1f", v) + (v > 3.5 ? " (thirsty land)" : v < 2.0 ? " (wet land)" : "");
    });
    param("baseflow", 0, 1, 0.05, rivers, &W::baseflow_share, fixed("%.0f%% of runoff", 100.0));
    param("lakes from", 0, 500, 10, rivers, &W::lake_min_depth_m, fixed("%.0f m deep"));
    param("lake evap.", 0, 3, 0.1, rivers, &W::lake_evaporation_scale, fixed("%.1f x potential"));

    out.push_back({"time speed", 0, TimeSpeed::kMaxPosition, 1, time_speed_, true,
                   [](double v) { return TimeSpeed::format(v); }, [](ViewSettings&, double) {},
                   Slider::Target::TimeSpeed});
    return out;
}

Rectangle ViewerApp::row_rect(std::size_t row) {
    return {static_cast<float>(kPanelX), static_cast<float>(kPanelY + 8 + static_cast<int>(row) * kLineHeight),
            static_cast<float>(kPanelWidth), static_cast<float>(kLineHeight)};
}

double ViewerApp::track_value(const Slider& sl, float x) {
    const double t = (static_cast<double>(x) - kTrackX0) / (kTrackX1 - kTrackX0);
    return sl.snap(sl.min + std::clamp(t, 0.0, 1.0) * (sl.max - sl.min));
}

void ViewerApp::apply_slider(const Slider& sl, double v) {
    switch (sl.target) {
        case Slider::Target::Zoom: camera_.set_zoom_percent(v); return;
        case Slider::Target::TimeSpeed: time_speed_ = v; return;
        case Slider::Target::Scene: break;
    }
    ViewSettings next = settings_;
    sl.set(next, v);
    apply(next, sl.label + " = " + sl.format(v));
}

bool ViewerApp::handle_sliders(Vector2 mouse) {
    const std::vector<Slider> list = sliders();
    const Panel p = build_panel(list);
    const std::vector<Row>& rows = p.rows;
    const Rectangle panel_rect{static_cast<float>(kPanelX), static_cast<float>(kPanelY),
                               static_cast<float>(kPanelWidth), static_cast<float>(rows.size() * kLineHeight + 16)};
    auto slider_at = [&](Vector2 point) -> int {
        for (std::size_t r = 0; r < rows.size(); ++r) {
            if (rows[r].slider >= 0 && CheckCollisionPointRec(point, row_rect(r))) return rows[r].slider;
        }
        return -1;
    };
    auto find = [&](const std::string& label) -> const Slider* {
        for (const Slider& sl : list) {
            if (sl.label == label) return &sl;
        }
        return nullptr;
    };

    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, panel_rect)) {
        ui_capture_ = true;
        for (const Switch& sw : p.switches) {
            if (CheckCollisionPointRec(mouse, sw.rect)) {
                toggle(sw.id, sw.arg);
                return false;
            }
        }
        for (std::size_t r = 0; r < rows.size(); ++r) {
            if (rows[r].section >= 0 && CheckCollisionPointRec(mouse, row_rect(r))) {
                toggle_section(static_cast<Section>(rows[r].section));
                return false;
            }
        }
        const int i = slider_at(mouse);
        if (i >= 0 && mouse.x >= kTrackX0 - 10 && mouse.x <= kTrackX1 + 10) {
            active_slider_ = list[static_cast<std::size_t>(i)].label;
            drag_value_ = list[static_cast<std::size_t>(i)].value;
            drag_applied_ = drag_value_;
        }
    }
    if (active_slider_) {
        const Slider* sl = find(*active_slider_);
        if (!sl) {
            active_slider_.reset();
        } else if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            drag_value_ = track_value(*sl, mouse.x);
            if (sl->live && drag_value_ != drag_applied_) {
                drag_applied_ = drag_value_;
                apply_slider(*sl, drag_value_);
            }
        } else {
            if (drag_value_ != drag_applied_) apply_slider(*sl, drag_value_);
            active_slider_.reset();
        }
    }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) ui_capture_ = false;

    // Mouse wheel over a slider: one step.
    const float wheel = GetMouseWheelMove();
    if (wheel != 0.0f && !active_slider_) {
        const int i = slider_at(mouse);
        if (i >= 0) {
            const Slider& sl = list[static_cast<std::size_t>(i)];
            const double v = sl.snap(sl.value + (wheel > 0.0f ? sl.step : -sl.step));
            if (v != sl.value) apply_slider(sl, v);
            return true;
        }
    }
    return CheckCollisionPointRec(mouse, panel_rect) && wheel != 0.0f;
}

ViewerApp::Panel ViewerApp::build_panel(const std::vector<Slider>& list) const {
    char b[160];
    Panel out;
    std::vector<Row>& rows = out.rows;
    // Rows of a folded section are left out (its header stays, with the
    // switches placed on it).
    bool folded = false;
    int skipped = 0;  // rows left out since the header
    auto header = [&](Section id, std::string title) {
        const bool open = section_open_[static_cast<std::size_t>(id)];
        rows.push_back({std::move(title), kAccent, -1, static_cast<int>(id)});
        folded = !open;
        skipped = 0;
    };
    // Places a switch on the last row, at x (or after the previous one).
    float next_x = 0.0f;
    auto sw = [&](Toggle id, bool on, std::string label, int arg = 0, bool box = false, float x = -1.0f,
                  std::string alt = {}) {
        if (folded && skipped > 0) return;  // on a row left out
        const Rectangle row = row_rect(rows.size() - 1);
        if (x >= 0.0f) next_x = x;
        const std::string shown = alt.empty() ? label : label + " / " + alt;
        const float text_w = box ? 0.0f : static_cast<float>(MeasureText(shown.c_str(), kFontSize)) + 8.0f;
        const float w = box ? static_cast<float>(kBoxSize) : static_cast<float>(kPillWidth) + 6.0f + text_w;
        out.switches.push_back({id, arg, on, std::move(label), box, {next_x, row.y, w, row.height}, std::move(alt)});
        next_x += w + (box ? 5.0f : 14.0f);
    };
    auto labelled = [&](const char* label) {
        if (folded) ++skipped;
        else rows.push_back({label, kText});
    };
    constexpr float kSwitchX = kTrackX0;
    auto add = [&](Color c, const char* f, auto... args) {
        if (folded) {
            ++skipped;
            return;
        }
        if constexpr (sizeof...(args) == 0) {
            rows.push_back({f, c});
        } else {
            std::snprintf(b, sizeof b, f, args...);
            rows.push_back({b, c});
        }
    };
    auto slider = [&](const char* label) {
        if (folded) {
            ++skipped;
            return;
        }
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (list[i].label == label) rows.push_back({"", kText, static_cast<int>(i)});
        }
    };
    const ViewSettings& s = settings_;
    std::snprintf(b, sizeof b, "SPHOREX VIEWER                       %d fps", GetFPS());
    header(Section::View, b);
    slider("zoom");
    slider("depth n");
    slider("shells M");
    labelled("radial mode");
    sw(Toggle::RadialMode, s.radial_mode == RadialMode::Linear, to_string(RadialMode::ConstantVolume), 0, false,
       kSwitchX, to_string(RadialMode::Linear));
    slider(s.planet ? "relief r_min" : "r_min");
    add(kDim, "cells          48 x 2^%d x %u = %zu", s.depth, s.num_shells, scene_.total_cells);
    add(kDim, "visible        %zu cells, %zu tris", scene_.cells.size(), scene_.triangle_count());
    slider("tessellation");
    if (scene_.tessellation_used < s.tessellation) add(kAccent, "tessellation auto-reduced to %d", scene_.tessellation_used);
    slider("explode");
    slider("shrink");
    add(kText, "colour         %s  [C K P]", to_string(s.color_mode));
    labelled("octants");
    for (int o = 0; o < 8; ++o) {
        sw(Toggle::Octant, ((s.octant_mask >> o) & 1u) != 0, std::string(1, static_cast<char>('1' + o)), o, true,
           o == 0 ? kSwitchX : -1.0f);
    }
    sw(Toggle::AllOctants, s.octant_mask == 0xFF, "all", 0, false, next_x + 6.0f);
    add(kText, "cut            %s  [H]", to_string(s.cut));
    slider("shell filter");
    labelled("show");
    sw(Toggle::Edges, show_edges_, "edges", 0, false, kSwitchX - 60.0f);
    sw(Toggle::Faces, show_faces_, "faces");
    sw(Toggle::Axes, show_axes_, "axes");
    if (edges_hidden_ && show_edges_) add(kAccent, "edges hidden: too many segments");
    if (s.planet && scene_.planet) {
        const procgen::VoxelPlanet& planet = *scene_.planet;
        header(Section::Planet, "PLANET");
        sw(Toggle::Planet, true, "on", 0, false, kSwitchX);
        slider("seed");
        slider("plates");
        slider("continental");
        slider(s.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction ? "sea (ocean %)" : "sea (km)");
        labelled("sea in");
        sw(Toggle::SeaMode, s.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction, "km", 0, false,
           kSwitchX, "ocean %");
        labelled("water");
        sw(Toggle::Water, s.show_water, s.show_water ? "shown" : "hidden", 0, false, kSwitchX);
        add(kDim, "relief         %.1f .. %.1f km%s, %.2f km/shell", planet.min_elevation_km(),
            planet.max_elevation_km(), s.config.voxels.fit_elevation_range ? " (fit)" : "", planet.km_per_shell());
        slider("equalization");
        header(Section::Tectonics, "TECTONICS");
        add(kDim, "plates (all rebuild the terrain):");
        for (const char* name : {"plate sizes", "plate spread", "radius", "area samples"}) slider(name);
        add(kDim, "motion and boundaries:");
        for (const char* name : {"slowest plate", "fastest plate", "relief speed", "speed effect", "transform at",
                                 "boundary warp", "warp freq.", "warp octaves"}) {
            slider(name);
        }
        add(kDim, "noise on features and terrain:");
        for (const char* name : {"feature var.", "feature freq.", "feature oct.", "roughness", "rough. freq.",
                                 "rough. oct."}) {
            slider(name);
        }
        header(Section::Relief, "RELIEF");
        add(kDim, "base levels (all rebuild the terrain):");
        for (const char* name : {"continents", "ocean floor", "shelf width", "land swell", "floor swell", "swell freq.",
                                 "swell octaves"}) {
            slider(name);
        }
        add(kDim, "converging plates:");
        for (const char* name : {"collision", "collision w.", "trench", "trench offset", "trench w.", "volcanic arc",
                                 "v. arc offset", "v. arc w.", "island arc", "i. arc offset", "i. arc w."}) {
            slider(name);
        }
        add(kDim, "spreading and sliding plates:");
        for (const char* name : {"ridge", "ridge w.", "rift", "rift w.", "rift shoulder", "shoulder off.", "transform",
                                 "transform w."}) {
            slider(name);
        }
        if (scene_.star_system) add_star_rows(*scene_.star_system, header, add, labelled, sw, slider);
        if (scene_.climate) add_climate_rows(*scene_.climate, header, add, slider);
        if (scene_.climate) add_ice_age_rows(header, add, labelled, sw, slider);
        if (scene_.climate && scene_.precipitation) {
            add_weather_rows(*scene_.climate, *scene_.precipitation, header, add, sw, slider);
        }
        if (const procgen::Rivers* rv = scene_.rivers.get()) add_river_rows(*rv, header, add, sw, slider);
    } else {
        header(Section::Planet, "PLANET");
        sw(Toggle::Planet, false, "off", 0, false, kSwitchX);
    }
    header(Section::Help, "HELP");
    {
        add(kDim, "sliders: drag, or mouse wheel for one step");
        add(kDim, "switches: click   colour [C K P], cut [H]");
        add(kDim, "F5 save planet.params, F12 screenshot");
        if (s.planet) add(kDim, "T stop / restart the time");
        add(kDim, "mouse: L-drag/R-drag rotate, wheel zoom");
        add(kDim, "click: select cell (empty = clear)");
        add(kDim, "arrows rotate, PgUp/PgDn zoom");
        add(kDim, "Space reset camera, Backspace unselect, Esc quit");
        add(kDim, "headers: click to fold / unfold a section");
    }
    return out;
}

template <typename Header, typename Add, typename Labelled, typename Sw, typename SliderRow>
void ViewerApp::add_star_rows(const procgen::StarSystem& star, Header& header, Add& add, Labelled& labelled, Sw& sw,
                              SliderRow& slider) const {
    constexpr double kDeg = 180.0 / kPi;
    const procgen::StarSystemParams& p = star.params();
    const double year = star.year_days();
    const double year_index = std::floor(time_days_ / year);
    header(Section::Star, "STAR");
    labelled("light");
    sw(Toggle::StarLight, star_light_, "camera", 0, false, static_cast<float>(kTrackX0), "star");
    if (star_light_) {
        labelled("starlight");
        sw(Toggle::DailyMean, daily_mean_, "instant", 0, false, static_cast<float>(kTrackX0), "daily mean");
    }
    slider("time speed");
    add(kDim, "date           year %.0f, day %.2f of %.1f", year_index + 1.0, time_days_ - year_index * year, year);
    const double sol = star.solar_day_hours();
    char day[48];
    if (std::isinf(sol)) std::snprintf(day, sizeof day, "tidally locked");
    else std::snprintf(day, sizeof day, "%.2f h", sol);
    add(kDim, "day            sidereal %.2f h, solar %s", p.sidereal_day_hours, day);
    add(kDim, "orbit          a %.2f AU, e %.3f, now %.3f AU", p.semi_major_axis_au, p.eccentricity,
        star.star_distance_au(time_days_));
    add(kDim, "axis           obliquity %.1f deg%s", p.obliquity_deg, p.obliquity_deg > 90.0 ? " (retrograde)" : "");
    add(kDim, "subsolar       lat %+.1f deg, %.0f W/m2", star.subsolar_latitude(time_days_) * kDeg,
        star.flux(time_days_));
    add(kDim, "daily mean     N pole %.0f, equator %.0f, S pole %.0f W/m2",
        star.daily_mean_irradiance(time_days_, 0.5 * kPi), star.daily_mean_irradiance(time_days_, 0.0),
        star.daily_mean_irradiance(time_days_, -0.5 * kPi));
    add(kDim, "star (rebuild the climate):");
    slider("luminosity");
    slider("star mass");
    slider("distance");
    slider("day length");
    const procgen::StarSystemParams& set = settings_.config.star_system;
    labelled("orbit, spin");
    sw(Toggle::StarRandom, !set.random, "from seed", 0, false, static_cast<float>(kTrackX0), "set");
    if (set.random) {
        slider("max eccentric.");
        slider("max obliquity");
    } else {
        slider("eccentricity");
        slider("periapsis");
        slider("start anomaly");
        slider("obliquity");
        slider("axis azimuth");
        slider("rotation");
    }
}

template <typename Header, typename Add, typename SliderRow>
void ViewerApp::add_climate_rows(const procgen::ClimateMap& m, Header& header, Add& add, SliderRow& slider) const {
    header(Section::Climate, "CLIMATE  (energy balance, land and sea)");
    add(kDim, "now            mean %.1f C, ice %.0f%% of the surface", m.global_mean_temperature(time_days_),
        100.0 * m.ice_area(time_days_));
    // Seasonal range at mid-latitudes: continentality.
    double land = 0.0, sea = 0.0, nl = 0.0, ns = 0.0;
    for (std::size_t i = 0; i < m.cell_count(); ++i) {
        const double lat = std::abs(m.cell_latitude(i)) * 180.0 / kPi;
        if (lat < 25.0 || lat > 55.0) continue;
        const double range = m.cell_annual_max(i) - m.cell_annual_min(i);
        if (m.land_fraction(i) > 0.9) land += range, nl += 1.0;
        if (m.land_fraction(i) < 0.1) sea += range, ns += 1.0;
    }
    add(kDim, "seasons 25-55  land %.0f K, sea %.0f K (max - min)", nl > 0.0 ? land / nl : 0.0,
        ns > 0.0 ? sea / ns : 0.0);
    add(kDim, "year           mean %.1f C, ice all year %.0f%%", m.global_annual_mean_temperature(),
        100.0 * m.permanent_ice_area());
    add(kDim, "sea ice        %.0f%% of the surface now", 100.0 * m.sea_ice_area(time_days_));
    if (m.permanent_ice_area() > 0.999) add(kAccent, "snowball planet");
    if (!m.converged()) add(kAccent, "climate spin-up stopped after %d years", m.spinup_years());
    add(kDim, "radiation (all rebuild the climate):");
    for (const char* name : {"greenhouse", "IR per K", "heat transport", "cloud ref.", "cloud shade", "cloud warming"}) {
        slider(name);
    }
    add(kDim, "surfaces:");
    for (const char* name : {"albedo sea", "albedo land", "albedo ice", "ice below", "ice blend", "lapse rate"}) {
        slider(name);
    }
    slider("start temp");

    header(Section::ClimateModel, "CLIMATE MODEL");
    add(kDim, "climate mesh   %zu cells (depth %d), converged in %d years", m.cell_count(), m.mesh_depth(),
        m.spinup_years());
    add(kDim, "heat storage (all rebuild the climate):");
    for (const char* name : {"ocean depth", "land heat", "coast mixing"}) slider(name);
    add(kDim, "sea ice:");
    for (const char* name : {"sea freezing", "ice conduct.", "thin ice", "ice brightens", "max sea ice"}) slider(name);
    add(kDim, "numerics:");
    for (const char* name : {"climate mesh", "steps/year", "zonal bands", "max spin-up", "tolerance"}) slider(name);
}

template <typename Header, typename Add, typename Labelled, typename Sw, typename SliderRow>
void ViewerApp::add_ice_age_rows(Header& header, Add& add, Labelled& labelled, Sw& sw, SliderRow& slider) const {
    header(Section::IceAge, "ICE AGE");
    slider("ice age");
    if (const procgen::Glaciation* g = scene_.glaciation.get()) {
        const procgen::StarSystemParams& o = g->star_params();
        add(kDim, "orbit then     obliquity %.2f deg, e %.3f, axis %.0f deg", o.obliquity_deg, o.eccentricity,
            o.axis_azimuth_deg);
        add(kDim, "ice sheets     %.1f%% of the surface, sea level %+.0f m", 100.0 * g->ice_sheet_area(),
            g->sea_level_change_m());
        // The range over the run: how deep the ice age went.
        double lo = 0.0;
        for (const procgen::Glaciation::Record& r : g->history()) lo = std::min(lo, r.sea_level_change_m);
        add(kDim, "lowest sea     %+.0f m in %.0f kyr", lo, g->years() / 1000.0);
    } else {
        add(kDim, "               (off: the sliders below apply once it runs)");
    }
    const procgen::GlacialParams& gp = settings_.config.glacial;
    add(kDim, "ice sheets (the run starts again):");
    labelled("snow from");
    sw(Toggle::IceSnow, gp.snowfall_from_precipitation, "formula", 0, false, kTrackX0, "rain model");
    if (!gp.snowfall_from_precipitation) {
        slider("snowfall");
        slider("snow per K");
    }
    slider("glacial step");
    slider("ice melt");
    slider("thickest ice");
    slider("ice flow");
    add(kDim, "orbital cycles:");
    slider("precession");
    slider("obliquity +-");
    slider("obliq. period");
    slider("eccentric. +-");
    slider("ecc. period");
}

template <typename Header, typename Add, typename Sw, typename SliderRow>
void ViewerApp::add_weather_rows(const procgen::ClimateMap& m, const procgen::Precipitation& pr, Header& header,
                                 Add& add, Sw& sw, SliderRow& slider) const {
    header(Section::Weather, "WEATHER");
    sw(Toggle::Clouds, show_clouds_, show_clouds_ ? "clouds shown" : "clouds hidden", 0, false, kTrackX0);
    if (show_clouds_ && !clouds_fit(settings_)) add(kDim, "clouds         (not over a cut or exploded planet)");
    add(kDim, "rain           %.2f m/yr (land %.2f, sea %.2f)", pr.global_precipitation_m(),
        pr.land_precipitation_m(), pr.sea_precipitation_m());
    int k = static_cast<int>(std::floor(time_days_ / pr.year_days() * pr.samples_per_year()));
    k = ((k % pr.samples_per_year()) + pr.samples_per_year()) % pr.samples_per_year();
    add(kDim, "rain belt      thermal equator at %+.1f deg now", pr.thermal_equator(k) * 180.0 / kPi);
    add(kDim, "Hadley cells   to %.0f deg from it (spin-adjusted)", pr.hadley_edge_deg());
    double cover = 0.0;
    const std::vector<double> field = pr.cloud_cover_field(time_days_);
    for (std::size_t i = 0; i < m.cell_count(); ++i) cover += m.cell_area(i) * field[i];
    add(kDim, "clouds         %.0f%% of the sky now, %.0f%% over the year", 100.0 * cover,
        100.0 * pr.global_cloud_cover());
    if (m.has_clouds()) {
        add(kDim, "cloud effect   shade %+.1f, greenhouse %+.1f W/m2", -m.cloud_shade_wm2(), m.cloud_greenhouse_wm2());
    }
    if (TimeSpeed::days_per_second(time_speed_) > kWeatherDaysPerSecond) {
        add(kDim, "               (cloud pattern held still: time too fast)");
    }
    add(kDim, "winds and rain (rebuild the climate):");
    slider("Hadley edge");
    slider("wind");
    slider("monsoon");
    slider("condensation");
    slider("rain from");
    slider("cloud feedback");
    add(kDim, "looks of the clouds:");
    slider("cloud size");
    slider("cloud detail");
    slider("cloud life");
    slider("cloud edges");

    header(Section::RainModel, "RAIN MODEL");
    add(kDim, "evaporation    %.2f m/yr, %d snapshots a year", pr.global_evaporation_m(), pr.samples_per_year());
    add(kDim, "winds (all rebuild the climate):");
    for (const char* name : {"wind turn", "cloud wind", "mixing"}) slider(name);
    add(kDim, "vapour:");
    for (const char* name : {"vapour at 0 C", "vapour per K", "sea evap.", "soil water"}) slider(name);
    add(kDim, "clouds and rain:");
    for (const char* name : {"condens. time", "lifted layer", "vapour height", "cloud decay", "rain time",
                             "cloud cover"}) {
        slider(name);
    }
    add(kDim, "model:");
    slider("rain radius");
    slider("rain spin-up");
}

template <typename Header, typename Add, typename Sw, typename SliderRow>
void ViewerApp::add_river_rows(const procgen::Rivers& rv, Header& header, Add& add, Sw& sw, SliderRow& slider) const {
    header(Section::Rivers, "RIVERS");
    sw(Toggle::Rivers, show_rivers_, show_rivers_ ? "shown" : "hidden", 0, false, kTrackX0);
    if (show_rivers_ && !clouds_fit(settings_)) add(kDim, "               (not over a cut or exploded planet)");
    add(kDim, "network        %zu river and %zu lake columns", rv.river_columns(), rv.lake_columns());
    add(kDim, "to the sea     %.0f thousand m3/s, %.0f%% of the land", rv.discharge_to_sea_m3s() / 1000.0,
        100.0 * rv.exorheic_land_share());
    add(kDim, "largest        %.0f thousand m3/s", rv.max_discharge_m3s() / 1000.0);
    slider("rivers from");
    slider("snow below");
    slider("snowmelt");
    slider("evaporation");
    slider("Budyko w");
    slider("baseflow");
    slider("lakes from");
    slider("lake evap.");
}

void ViewerApp::draw_status_panel() const {
    const std::vector<Slider> list = sliders();
    const Panel p = build_panel(list);
    const std::vector<Row>& rows = p.rows;
    panel(kPanelX, kPanelY, kPanelWidth, static_cast<int>(rows.size()) * kLineHeight + 16);
    const Vector2 mouse = GetMousePosition();
    for (const Switch& sw : p.switches) {
        const bool hot = !active_slider_ && CheckCollisionPointRec(mouse, sw.rect);
        const float cy = sw.rect.y + sw.rect.height * 0.5f - 1.0f;
        const Color on_color{90, 160, 230, 255};
        const Color off_color{70, 78, 98, 255};
        if (sw.box) {
            const Rectangle box{sw.rect.x, cy - kBoxSize * 0.5f, float(kBoxSize), float(kBoxSize)};
            DrawRectangleRounded(box, 0.3f, 4, sw.on ? on_color : off_color);
            if (hot) DrawRectangleRoundedLinesEx(box, 0.3f, 4, 1.5f, kAccent);
            const int tw = MeasureText(sw.label.c_str(), 16);
            DrawText(sw.label.c_str(), static_cast<int>(box.x + static_cast<float>(kBoxSize - tw) * 0.5f), static_cast<int>(box.y + 1),
                     16, sw.on ? kText : kDim);
            continue;
        }
        const Rectangle pill{sw.rect.x, cy - kPillHeight * 0.5f, float(kPillWidth), float(kPillHeight)};
        DrawRectangleRounded(pill, 1.0f, 8, sw.on ? on_color : off_color);
        const float r = kPillHeight * 0.5f - 2.0f;
        DrawCircleV({sw.on ? pill.x + pill.width - r - 2.0f : pill.x + r + 2.0f, cy}, r, hot ? kAccent : kText);
        const int tx = static_cast<int>(pill.x + kPillWidth + 6);
        const int ty = static_cast<int>(sw.rect.y);
        if (sw.alt.empty()) {
            DrawText(sw.label.c_str(), tx, ty, kFontSize, hot ? kAccent : (sw.on ? kText : kDim));
        } else {
            const Color active = hot ? kAccent : kText;
            const std::string off_text = sw.label + " / ";
            DrawText(off_text.c_str(), tx, ty, kFontSize, sw.on ? kDim : active);
            DrawText(sw.alt.c_str(), tx + MeasureText(off_text.c_str(), kFontSize), ty, kFontSize, sw.on ? active : kDim);
        }
    }
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const Rectangle rect = row_rect(r);
        const int y = static_cast<int>(rect.y);
        if (rows[r].section >= 0) {
            // A triangle that points down when open, right when folded.
            const bool open = section_open_[static_cast<std::size_t>(rows[r].section)];
            const bool hot = !active_slider_ && CheckCollisionPointRec(mouse, rect) &&
                             std::none_of(p.switches.begin(), p.switches.end(), [&](const Switch& sw) {
                                 return CheckCollisionPointRec(mouse, sw.rect);
                             });
            const Color c = hot ? kText : kAccent;
            const float cx = static_cast<float>(kPanelX + 16);
            const float cy = rect.y + rect.height * 0.5f - 2.0f;
            if (open) DrawTriangle({cx - 5.0f, cy - 3.0f}, {cx, cy + 4.0f}, {cx + 5.0f, cy - 3.0f}, c);
            else DrawTriangle({cx - 3.0f, cy - 5.0f}, {cx - 3.0f, cy + 5.0f}, {cx + 4.0f, cy}, c);
            DrawText(rows[r].text.c_str(), kPanelX + 28, y, kFontSize, c);
            continue;
        }
        if (rows[r].slider < 0) {
            DrawText(rows[r].text.c_str(), kPanelX + 10, y, kFontSize, rows[r].color);
            continue;
        }
        const Slider& sl = list[static_cast<std::size_t>(rows[r].slider)];
        const bool active = active_slider_ && *active_slider_ == sl.label;
        const bool hot = active || (!active_slider_ && CheckCollisionPointRec(mouse, rect));
        const double v = active ? drag_value_ : sl.value;
        const float t = sl.max > sl.min ? static_cast<float>((v - sl.min) / (sl.max - sl.min)) : 0.0f;
        const float cy = rect.y + rect.height * 0.5f - 1.0f;
        const float kx = kTrackX0 + t * static_cast<float>(kTrackX1 - kTrackX0);
        DrawText(sl.label.c_str(), kPanelX + 10, y, kFontSize, hot ? kAccent : kText);
        DrawRectangleRounded({float(kTrackX0), cy - 3.0f, float(kTrackX1 - kTrackX0), 6.0f}, 1.0f, 6,
                             {70, 78, 98, 255});
        DrawRectangleRounded({float(kTrackX0), cy - 3.0f, kx - kTrackX0, 6.0f}, 1.0f, 6,
                             sl.live ? Color{90, 160, 230, 255} : Color{200, 160, 60, 255});
        DrawCircleV({kx, cy}, hot ? 8.0f : 7.0f, hot ? kAccent : kText);
        std::string value = sl.format(v);
        if (active && !sl.live && v != sl.value) value += "  (release)";
        DrawText(value.c_str(), kTrackX1 + 14, y, kFontSize, active ? kAccent : kText);
    }
}

}  // namespace sphorex::viewer
