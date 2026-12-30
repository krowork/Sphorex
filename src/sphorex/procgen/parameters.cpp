#include "sphorex/procgen/parameters.hpp"
#include "sphorex/procgen/named_values.hpp"
#include "../climate/detail.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <istream>
#include <iterator>
#include <ostream>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <variant>

namespace sphorex::procgen {

namespace {

using Ref = std::variant<double*, int*, std::uint64_t*, bool*, terrain::SeaLevel::Mode*>;

struct Entry {
    const char* name;
    Ref ref;
    const char* description;
    Affects affects;
};

std::vector<Entry> table(PlanetConfig& c) {
    terrain::TectonicParams& t = c.tectonics;
    terrain::ReliefParams& r = t.relief;
    terrain::ColumnTerrainParams& v = c.columns;
    star::StarSystemParams& s = c.star_system;
    star::MoonParams& m = c.moon;
    climate::ClimateParams& k = c.climate;
    surface::GlacialParams& g = c.glacial;
    climate::PrecipitationParams& w = c.precipitation;
    clouds::CloudParams& cl = c.clouds;
    surface::RiverParams& rv = c.rivers;
    // What each feeds. Of the clouds, those that make their genera shade and
    // warm the climate as well (CloudGenera::radiative_cover()). The melt of
    // snow and ice is the rivers' and the ice age's alone (the climate's
    // precipitation only says when it snows).
    constexpr Affects terrain = Affects::Terrain, sea = Affects::Sea, star = Affects::Star, moon = Affects::Moon,
                      climate = Affects::Climate, genera = Affects::CloudGenera, ice_age = Affects::IceAge,
                      clouds = Affects::Clouds, rivers = Affects::Rivers, biomes = Affects::Biomes;
    return {
        // Plates.
        {"seed", &t.seed, "random seed", terrain | star | moon | clouds},
        {"plate_count", &t.plate_count, "number of plates (2..255)", terrain},
        {"continental_fraction", &t.continental_fraction, "target share of the surface on continental plates (0..1)", terrain},
        {"planet_radius_km", &t.planet_radius_km, "physical radius: distances, winds and areas", terrain | moon},
        {"plate_size_variation", &t.plate_size_variation, "0 = similar plate sizes .. 1 = very different", terrain},
        {"plate_center_candidates", &t.plate_center_candidates, "1 = random plate centres, higher = more evenly spread", terrain},
        {"min_plate_speed", &t.min_plate_speed, "slowest fictitious plate rotation (relative speed 1 = full relief)", terrain},
        {"max_plate_speed", &t.max_plate_speed, "fastest fictitious plate rotation", terrain},
        {"boundary_warp", &t.boundary_warp, "irregularity of plate boundaries (0 = geodesic)", terrain},
        {"boundary_warp_frequency", &t.boundary_warp_frequency, "frequency of the boundary irregularity", terrain},
        {"boundary_warp_octaves", &t.boundary_warp_octaves, "noise octaves of the boundary irregularity", terrain},
        {"transform_ratio", &t.transform_ratio, "normal/shear ratio below which a boundary is a transform fault", terrain},
        {"speed_influence", &t.speed_influence, "0 = same relief everywhere .. 1 = relief proportional to speed", terrain},
        {"feature_variability", &t.feature_variability, "random modulation of features along boundaries (0..1)", terrain},
        {"feature_frequency", &t.feature_frequency, "frequency of that modulation", terrain},
        {"feature_octaves", &t.feature_octaves, "noise octaves of that modulation", terrain},
        {"roughness_km", &t.roughness_km, "peak amplitude of small-scale noise", terrain},
        {"roughness_frequency", &t.roughness_frequency, "frequency of small-scale noise", terrain},
        {"roughness_octaves", &t.roughness_octaves, "noise octaves of small-scale noise", terrain},
        // Relief.
        {"relief.continental_elevation_km", &r.continental_elevation_km, "base level of continents", terrain},
        {"relief.oceanic_elevation_km", &r.oceanic_elevation_km, "base level of the ocean floor", terrain},
        {"relief.margin_width_km", &r.margin_width_km, "width of the continent/ocean transition", terrain},
        {"relief.continental_variation_km", &r.continental_variation_km, "large-scale undulation of continents", terrain},
        {"relief.oceanic_variation_km", &r.oceanic_variation_km, "large-scale undulation of the ocean floor", terrain},
        {"relief.base_variation_frequency", &r.base_variation_frequency, "frequency of that undulation", terrain},
        {"relief.base_variation_octaves", &r.base_variation_octaves, "noise octaves of that undulation", terrain},
        {"relief.collision_height_km", &r.collision_height_km, "continent-continent collision range", terrain},
        {"relief.collision_width_km", &r.collision_width_km, "", terrain},
        {"relief.trench_depth_km", &r.trench_depth_km, "trench on a subducting oceanic plate", terrain},
        {"relief.trench_offset_km", &r.trench_offset_km, "", terrain},
        {"relief.trench_width_km", &r.trench_width_km, "", terrain},
        {"relief.volcanic_arc_height_km", &r.volcanic_arc_height_km, "arc inland of an ocean-continent boundary", terrain},
        {"relief.volcanic_arc_offset_km", &r.volcanic_arc_offset_km, "", terrain},
        {"relief.volcanic_arc_width_km", &r.volcanic_arc_width_km, "", terrain},
        {"relief.island_arc_height_km", &r.island_arc_height_km, "arc on the overriding plate (ocean-ocean)", terrain},
        {"relief.island_arc_offset_km", &r.island_arc_offset_km, "", terrain},
        {"relief.island_arc_width_km", &r.island_arc_width_km, "", terrain},
        {"relief.ridge_height_km", &r.ridge_height_km, "mid-ocean ridge", terrain},
        {"relief.ridge_width_km", &r.ridge_width_km, "", terrain},
        {"relief.rift_depth_km", &r.rift_depth_km, "continental rift valley", terrain},
        {"relief.rift_width_km", &r.rift_width_km, "", terrain},
        {"relief.rift_shoulder_height_km", &r.rift_shoulder_height_km, "", terrain},
        {"relief.rift_shoulder_offset_km", &r.rift_shoulder_offset_km, "", terrain},
        {"relief.transform_height_km", &r.transform_height_km, "ridge along a transform fault", terrain},
        {"relief.transform_width_km", &r.transform_width_km, "", terrain},
        // Hotspots.
        {"hotspots.count", &t.hotspots.count, "hotspots under the plates (0..1000): chains of volcanic islands on the oceanic ones", terrain},
        {"hotspots.height_km", &t.hotspots.height_km, "top of the strongest new volcanoes over relief.oceanic_elevation_km", terrain},
        {"hotspots.weakest", &t.hotspots.weakest, "share of that height the weakest hotspots reach (0..1)", terrain},
        {"hotspots.width_km", &t.hotspots.width_km, "distance at which 1/e of a volcano's height is left", terrain},
        {"hotspots.speed_km_per_myr", &t.hotspots.speed_km_per_myr, "how far a relative speed of 1 carries a volcano in a million years", terrain},
        {"hotspots.interval_myr", &t.hotspots.interval_myr, "million years between a volcano and the next", terrain},
        {"hotspots.oldest_myr", &t.hotspots.oldest_myr, "age of the oldest volcanoes of a chain", terrain},
        {"hotspots.sinking_km", &t.hotspots.sinking_km, "how much a volcano sinks in its first 10 million years", terrain},
        // Columns.
        {"grid.depth", &v.depth, "depth of the grid (24*2^depth columns)", terrain},
        {"fit_elevation_range", &v.fit_elevation_range, "true = the plates' own relief, false = clamped to a fixed range", terrain},
        {"min_elevation_km", &v.min_elevation_km, "bottom of the fixed range", terrain},
        {"max_elevation_km", &v.max_elevation_km, "top of the fixed range", terrain},
        // Sea.
        {"sea.mode", &c.sea.mode, "elevation | ocean_fraction", sea},
        {"sea.value", &c.sea.value, "sea level in km, or share of the surface under water (0..1)", sea},
        // Star, orbit and spin.
        {"star.mass_solar", &s.star_mass_solar, "star mass in solar masses (sets the year, and the luminosity when that is 0)", star},
        {"star.luminosity_solar", &s.star_luminosity_solar, "star luminosity in solar luminosities (0 = from the mass, main sequence)", star},
        {"star.radius_solar", &s.star_radius_solar, "star radius in solar radii, for eclipses (0 = from the mass, main sequence)", star},
        {"orbit.semi_major_axis_au", &s.semi_major_axis_au, "semi-major axis in AU", star},
        {"orbit.random", &s.random,
         "true = eccentricity, phases, obliquity and axis azimuth come from the seed", star},
        {"orbit.max_eccentricity", &s.max_eccentricity, "upper bound of the random eccentricity", star},
        {"orbit.eccentricity", &s.eccentricity, "eccentricity [0, 1) (when not random)", star},
        {"orbit.mean_anomaly_deg", &s.mean_anomaly_deg, "mean anomaly at t = 0, 0 = periapsis (when not random)", star},
        {"spin.sidereal_day_hours", &s.sidereal_day_hours, "rotation period relative to the stars", star},
        {"spin.max_obliquity_deg", &s.max_obliquity_deg, "upper bound of the random obliquity", star},
        {"spin.obliquity_deg", &s.obliquity_deg, "axis tilt from the orbit normal, > 90 = retrograde (when not random)", star},
        {"spin.axis_azimuth_deg", &s.axis_azimuth_deg,
         "tilt direction from the periapsis, 0 = northern summer at periapsis (when not random)", star},
        {"spin.rotation_deg", &s.rotation_deg, "prime meridian angle at t = 0 (when not random)", star},
        // Moon.
        {"moon.present", &m.present, "true = the planet has a moon", moon},
        {"moon.radius_km", &m.radius_km, "radius of the moon", moon},
        {"moon.density_g_cm3", &m.density_g_cm3, "density of the moon: its mass, with its radius", moon},
        {"moon.albedo", &m.albedo, "geometric albedo of the moon (0..1)", moon},
        {"moon.planet_density_g_cm3", &m.planet_density_g_cm3, "density of the planet: its mass, with planet_radius_km", moon},
        {"moon.semi_major_axis_km", &m.semi_major_axis_km, "semi-major axis of the moon's orbit (sets the month)", moon},
        {"moon.eccentricity", &m.eccentricity, "eccentricity of the moon's orbit [0, 1)", moon},
        {"moon.inclination_deg", &m.inclination_deg, "tilt from the planet's orbital plane [0, 90]", moon},
        {"moon.retrograde", &m.retrograde, "true = it goes round against the planet's turn round the star", moon},
        {"moon.node_regression_years", &m.node_regression_years, "period of the turn of the nodes (0 = none)", moon},
        {"moon.apsidal_precession_years", &m.apsidal_precession_years, "period of the turn of the periapsis (0 = none)", moon},
        {"moon.random", &m.random, "true = the node, periapsis and start of the orbit come from the seed", moon},
        {"moon.node_longitude_deg", &m.node_longitude_deg, "ascending node from the planet's periapsis (when not random)", moon},
        {"moon.periapsis_argument_deg", &m.periapsis_argument_deg, "periapsis from the ascending node (when not random)", moon},
        {"moon.mean_anomaly_deg", &m.mean_anomaly_deg, "mean anomaly at t = 0 (when not random)", moon},
        // Climate (zonal energy balance model).
        {"climate.steps_per_year", &k.steps_per_year, "time steps (and stored snapshots) per orbit", climate},
        {"climate.olr_a_wm2", &k.olr_a_wm2, "infrared emitted at 0 C, W/m2 (lower = stronger greenhouse)", climate},
        {"climate.olr_b_wm2k", &k.olr_b_wm2k, "increase of the emitted infrared per kelvin", climate},
        {"climate.diffusion_wm2k", &k.diffusion_wm2k, "heat transport from warm to cold latitudes", climate},
        {"climate.anomaly_diffusion", &k.anomaly_diffusion, "share of that transport that evens out land and sea along a latitude (0..1)", climate},
        {"climate.mixed_layer_depth_m", &k.mixed_layer_depth_m, "ocean depth that stores heat (damps the seasons)", climate},
        {"climate.albedo_ocean", &k.albedo_ocean, "albedo of the open sea (seen from space)", climate},
        {"climate.albedo_land", &k.albedo_land, "albedo of land without snow", climate},
        {"climate.land_heat_capacity_m", &k.land_heat_capacity_m,
         "heat capacity of land, in metres of water (small = strong seasons inland)", climate},
        {"climate.coast_exchange_wm2k", &k.coast_exchange_wm2k, "heat exchange between the land and sea of a cell", climate},
        {"climate.sea_freezing_c", &k.sea_freezing_c, "freezing point of sea water (C)", climate},
        {"climate.sea_ice_conductivity_wmk", &k.sea_ice_conductivity_wmk, "heat conduction through sea ice (W/m/K)", climate},
        {"climate.thin_ice_m", &k.thin_ice_m, "sea ice thinner than this is broken by leads and insulates less", climate},
        {"climate.sea_ice_albedo_thickness_m", &k.sea_ice_albedo_thickness_m,
         "sea ice this thick is nearly as bright as albedo_ice", climate},
        {"climate.sea_ice_max_m", &k.sea_ice_max_m, "sea ice stops thickening here; the deep ocean warms its base", climate},
        {"climate.ocean_ice_flux_wm2", &k.ocean_ice_flux_wm2, "heat the ocean brings to the base of sea ice (W/m2)", climate},
        {"climate.ocean_currents", &k.ocean_currents, "strength of the wind-driven sea currents, times the Earth's (0 = none)", climate},
        {"climate.upwelling", &k.upwelling, "strength of the cold water the wind brings up at coasts, times the Earth's (0 = none)", climate},
        {"climate.grid_depth", &k.grid_depth, "depth of the climate mesh (24*2^depth cells)", climate},
        {"climate.albedo_ice", &k.albedo_ice, "albedo of ice and snow", climate},
        {"climate.ice_temperature_c", &k.ice_temperature_c, "ice covers a surface colder than this (C)", climate},
        {"climate.ice_transition_k", &k.ice_transition_k, "width of the ice / ice-free transition", climate},
        {"climate.initial_temperature_c", &k.initial_temperature_c,
         "uniform starting temperature: warm or snowball climate", climate},
        {"climate.lapse_rate_k_per_km", &k.lapse_rate_k_per_km, "cooling with height above the sea", climate},
        {"climate.cloud_albedo", &k.cloud_albedo, "share of the starlight a full cloud deck sends back (shade)", climate},
        {"climate.cloud_greenhouse_wm2", &k.cloud_greenhouse_wm2, "infrared a full cloud deck holds back (greenhouse)", climate},
        {"glacial.step_years", &g.step_years, "years per glacial step (one climate per step)", ice_age},
        {"glacial.snowfall_from_precipitation", &g.snowfall_from_precipitation,
         "true = snow from the precipitation model; false = the snowfall_* formula", ice_age},
        {"glacial.snowfall_m_per_year", &g.snowfall_m_per_year, "snowfall at 0 C, in m of ice per year (formula)", ice_age},
        {"glacial.snowfall_per_k", &g.snowfall_per_k, "relative change of snowfall per kelvin (cold air is dry)", ice_age},
        {"glacial.max_ice_m", &g.max_ice_m, "thickest ice sheet", ice_age},
        {"glacial.ice_flow_per_kyr", &g.ice_flow_per_kyr, "share of an ice surface step between cells that evens out per kyr", ice_age},
        {"cycles.precession_kyr", &g.cycles.precession_kyr, "period of the precession of the spin axis (0 = none)", ice_age},
        {"cycles.obliquity_amplitude_deg", &g.cycles.obliquity_amplitude_deg, "swing of the obliquity", ice_age},
        {"cycles.obliquity_kyr", &g.cycles.obliquity_kyr, "period of the obliquity cycle", ice_age},
        {"cycles.eccentricity_amplitude", &g.cycles.eccentricity_amplitude, "swing of the eccentricity", ice_age},
        {"cycles.eccentricity_kyr", &g.cycles.eccentricity_kyr, "period of the eccentricity cycle", ice_age},
        // Winds, moisture and precipitation.
        {"precip.hadley_edge_deg", &w.hadley_edge_deg, "thermal equator to subtropical highs on an Earth-like day", climate},
        {"precip.belt_shift", &w.belt_shift, "how far the rain belts follow the warmest latitude through the year (0..1)", climate},
        {"precip.wind_speed_ms", &w.wind_speed_ms, "peak wind of the pressure belts (m/s)", climate},
        {"precip.polar_high", &w.polar_high, "polar highs in their winter, against the subtropical ones (0..1)", climate},
        {"precip.thermal_pressure_per_k", &w.thermal_pressure_per_k, "monsoon low (or winter high) per kelvin of land warmer (colder) than the sea, against its yearly mean", climate},
        {"precip.max_deflection_deg", &w.max_deflection_deg, "turn of the wind from the pressure gradient by the spin", climate},
        {"precip.vapor_at_0c_mm", &w.vapor_at_0c_mm, "water vapour of a saturated column at 0 C (mm)", climate},
        {"precip.vapor_per_k", &w.vapor_per_k, "relative rise of the saturated vapour per kelvin", climate},
        {"precip.evaporation_days", &w.evaporation_days, "air over open sea nears saturation in this", climate},
        {"precip.soil_capacity_mm", &w.soil_capacity_mm, "water a wet soil holds for evaporation (mm)", climate},
        {"precip.condensation_humidity", &w.condensation_humidity, "relative humidity above which vapour condenses into clouds", climate},
        {"precip.boundary_layer_km", &w.boundary_layer_km, "depth of the air lifted by converging winds", climate},
        {"precip.cloud_wind_scale", &w.cloud_wind_scale, "wind where low clouds drift, times the surface wind", climate},
        {"precip.thermal_wind", &w.thermal_wind, "westerly wind aloft, times the thermal wind of the temperatures", climate},
        {"precip.storm_ascent_mm_s", &w.storm_ascent_mm_s,
         "ascent of the travelling storms per m/s per km of thermal wind (mm/s; their rain)", climate},
        {"precip.cloud_dissipation_hours", &w.cloud_dissipation_hours, "clouds evaporate in dry air in this", climate},
        {"precip.autoconversion_mm", &w.autoconversion_mm, "cloud water a cloud holds before it rains (mm)", climate},
        {"precip.precipitation_hours", &w.precipitation_hours, "cloud water above it falls in this", climate},
        {"precip.cloud_cover_mm", &w.cloud_cover_mm, "cloud water that hides 63% of the sky at 15 C (mm; less in colder air)", climate},
        {"precip.mixing_m2_per_s", &w.mixing_m2_per_s, "eddy mixing of the vapour and the clouds (0..1e7)", climate},
        {"precip.snow_temperature_c", &w.snow.snow_temperature_c, "precipitation is snow below this surface temperature (C)", climate},
        {"precip.melt_mm_per_degree_day", &w.snow.melt_mm_per_degree_day, "snow and ice melted per degree-day above it (mm of water)", rivers | ice_age},
        {"precip.spinup_years", &w.spinup_years, "years run before the recorded one", climate},
        {"precip.feedback_passes", &w.feedback_passes, "climate solved again under its clouds (0 = clouds do not heat or cool)", climate},
        // Clouds as seen (their pattern comes from the seed).
        {"clouds.scale_km", &cl.scale_km, "size of the largest cloud systems", clouds},
        {"clouds.octaves", &cl.octaves, "noise octaves of the cloud detail", clouds},
        {"clouds.lifetime_hours", &cl.lifetime_hours, "a cloud pattern forms and dissolves in this", clouds},
        {"clouds.softness", &cl.softness, "softness of the cloud edges (0..1)", clouds},
        {"clouds.water_content_g_m3", &cl.water_content_g_m3, "water in a cloud (g/m3 = mm per km of depth)", clouds | genera},
        {"clouds.lowest_base_km", &cl.lowest_base_km, "base of the lowest clouds, over the mean ground around them (km); drier air's are higher", clouds | genera},
        {"clouds.base_relief_km", &cl.base_relief_km, "the bases of the single clouds lie up to this much lower or higher (km)", clouds},
        {"clouds.cloud_km", &cl.cloud_km, "size of the single clouds within the cloud systems (km; 0 = whole systems)", clouds | genera},
        {"clouds.tropopause_km", &cl.tropopause_km, "no cloud rises above this, over the sea level (km)", clouds},
        {"clouds.rain_from_mm_day", &cl.rain_from_mm_day, "rain and snow are shown falling where there is at least this much (mm per day)", clouds},
        {"clouds.storms", &cl.storms, "travelling lows in each hemisphere (0 = none)", clouds},
        {"clouds.storm_radius_km", &cl.storm_radius_km, "from a low's centre to its strongest winds", clouds},
        {"clouds.storm_wind_ms", &cl.storm_wind_ms, "strongest winds of a low (m/s)", clouds},
        {"clouds.storm_days", &cl.storm_days, "a low forms, travels and fades in this", clouds},
        {"clouds.storm_air_hours", &cl.storm_air_hours, "warm and cold air a low brings, in hours of its winds (0 = none)", clouds},
        {"clouds.high_depth_km", &cl.high_depth_km, "depth of the high ice clouds over the others, at their mean (km; 0 = none)", clouds | genera},
        {"clouds.genus_feedback", &cl.genus_feedback, "how much each cloud genus shades and warms the climate its own way (0 = by the cover alone, 1 = fully)", clouds | genera},
        // Rivers and lakes.
        {"rivers.pet_mm_per_day_per_k", &rv.pet_mm_per_day_per_k, "potential evaporation per kelvin above 0 C (mm/day)", rivers | biomes},
        {"rivers.budyko_omega", &rv.budyko_omega, "shape of the Budyko curve (> 1; higher = more evaporates)", rivers},
        {"rivers.baseflow_share", &rv.baseflow_share, "share of the runoff that flows through the ground, evenly all year", rivers},
        {"rivers.lake_min_depth_m", &rv.lake_min_depth_m, "shallower depression fills are flats, not lakes (m)", rivers},
        {"rivers.lake_evaporation_scale", &rv.lake_evaporation_scale, "open water evaporates this times the potential", rivers},
        {"rivers.river_min_discharge_m3s", &rv.river_min_discharge_m3s, "least annual discharge of a river at grid.depth 13; doubles per level coarser, halves per level finer (m3/s)", rivers},
        {"rivers.river_min_basin_width", &rv.river_min_basin_width, "least mean width of the basin where a river starts, in columns; keeps parallel strips of water on smooth slopes from being rivers (<= 1 = any)", rivers},
        {"rivers.seasons", &rv.seasons, "seasonal discharges kept per year", rivers},
    };
}

[[noreturn]] void bad_value(std::string_view name, std::string_view value) {
    throw std::invalid_argument("invalid value '" + std::string(value) + "' for parameter '" + std::string(name) + "'");
}

std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

template <typename T>
void parse_number(std::string_view name, std::string_view text, T& out) {
    T value{};
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) bad_value(name, text);
    out = value;
}

/// Names of older parameter files that no longer do anything.
constexpr std::string_view kIgnoredParameters[] = {
    "precip.planet_radius_km",        // planet_radius_km is the planet's only radius
    "precip.moisture_scale_km",       // follows from precip.vapor_per_k and climate.lapse_rate_k_per_km
    "precip.condensation_hours",      // made next to no difference: fixed
    "precip.cloud_level_km",          // likewise
    "orbit.periapsis_longitude_deg",  // turned the orbit and the axis alike: nothing changed on the planet
    "area_samples",                   // only the accuracy of the plates' areas: fixed
    // The planet was once made of shells of rock, water and air, and the sea
    // stood on one of their boundaries:
    "grid.radius",
    "grid.r_min",
    "grid.num_shells",
    "sky_km",
    "equalization",
    // Still in ClimateParams, but not properties of a planet:
    "climate.bands",
    "climate.tolerance_k",
    "climate.max_spinup_years",
    "climate.cloud_reference_cover",
};

/// Names of older parameter files. Sets what took their place and returns
/// true, or returns false if `name` is not one of them.
bool set_former_parameter(PlanetConfig& c, std::string_view name, std::string_view value) {
    climate::PrecipitationParams& w = c.precipitation;
    if (name == "rivers.snow_temperature_c") {
        parse_number(name, value, w.snow.snow_temperature_c);
    } else if (name == "rivers.melt_mm_per_degree_day") {
        parse_number(name, value, w.snow.melt_mm_per_degree_day);
    } else if (name == "glacial.melt_m_per_degree_day") {
        // Metres of ice, to mm of water. Older files give the rivers' melt
        // after it, which then stands for both.
        double ice_m = 0.0;
        parse_number(name, value, ice_m);
        w.snow.melt_mm_per_degree_day = ice_m * 1000.0 * climate::detail::kIceToWater;
    } else if (name == "reference_rate") {
        // Only the plates' speeds over it mattered; older files give them
        // before it.
        double rate = 0.0;
        parse_number(name, value, rate);
        if (!(rate > 0.0)) bad_value(name, value);
        c.tectonics.min_plate_speed /= rate;
        c.tectonics.max_plate_speed /= rate;
    } else if (name == "grid.radial_mode") {
        // How those shells were spread (kIgnoredParameters).
        if (value != "linear" && value != "constant_volume") bad_value(name, value);
    } else if (std::ranges::find(kIgnoredParameters, name) != std::end(kIgnoredParameters)) {
        double ignored = 0.0;
        parse_number(name, value, ignored);
    } else {
        return false;
    }
    return true;
}

struct Format {
    std::string operator()(const double* p) const {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.10g", *p);
        return buf;
    }
    std::string operator()(const int* p) const { return std::to_string(*p); }
    std::string operator()(const std::uint64_t* p) const { return std::to_string(*p); }
    std::string operator()(const bool* p) const { return *p ? "true" : "false"; }
    std::string operator()(const terrain::SeaLevel::Mode* p) const {
        return *p == terrain::SeaLevel::Mode::Elevation ? "elevation" : "ocean_fraction";
    }
};

}  // namespace

bool is_viewer_parameter(std::string_view name) {
    constexpr std::string_view kGroups[] = {kViewerPrefix, "deep.heaps.", "deep.view."};
    constexpr std::string_view kNames[] = {"deep.pixels", "deep.far_coarser", "deep.height_m", "deep.cache",
                                           "deep.edits",  "deep.max_fps",  "deep.cloud_pixels"};
    return std::ranges::any_of(kGroups, [&](std::string_view group) { return name.starts_with(group); }) ||
           std::ranges::find(kNames, name) != std::end(kNames);
}

std::vector<ParameterInfo> list_parameters(const PlanetConfig& config) {
    PlanetConfig copy = config;
    std::vector<ParameterInfo> out;
    for (const Entry& e : table(copy)) {
        out.push_back({e.name, std::visit(Format{}, e.ref), e.description, e.affects});
    }
    return out;
}

Affects changed(const PlanetConfig& a, const PlanetConfig& b) {
    if (a == b) return Affects::None;
    // `a` with the named values of `b`: what is left to differ has no name.
    PlanetConfig rest = a, other = b;
    const std::vector<Entry> from = table(other);
    const std::vector<Entry> to = table(rest);
    Affects out = Affects::None;
    for (std::size_t i = 0; i < to.size(); ++i) {
        std::visit(
            [&](auto* p) {
                const auto* q = std::get<decltype(p)>(from[i].ref);
                if (*p == *q) return;
                *p = *q;
                out |= to[i].affects;
            },
            to[i].ref);
    }
    return rest == b ? out : Affects::All;
}

void set_parameter(PlanetConfig& config, std::string_view name, std::string_view value_in) {
    name = trim(name);
    const std::string_view value = trim(value_in);
    for (const Entry& e : table(config)) {
        if (name != e.name) continue;
        std::visit(
            [&](auto* p) {
                using T = std::remove_pointer_t<decltype(p)>;
                if constexpr (std::is_same_v<T, bool>) {
                    if (value == "true" || value == "1" || value == "on") *p = true;
                    else if (value == "false" || value == "0" || value == "off") *p = false;
                    else bad_value(name, value);
                } else if constexpr (std::is_same_v<T, terrain::SeaLevel::Mode>) {
                    if (value == "elevation") *p = terrain::SeaLevel::Mode::Elevation;
                    else if (value == "ocean_fraction") *p = terrain::SeaLevel::Mode::OceanFraction;
                    else bad_value(name, value);
                } else {
                    parse_number(name, value, *p);
                }
            },
            e.ref);
        return;
    }
    if (set_former_parameter(config, name, value)) return;
    throw std::invalid_argument("unknown parameter '" + std::string(name) + "'");
}

void set_parameter(PlanetConfig& config, std::string_view assignment) {
    const auto eq = assignment.find('=');
    if (eq == std::string_view::npos) {
        throw std::invalid_argument("expected name=value, got '" + std::string(assignment) + "'");
    }
    set_parameter(config, assignment.substr(0, eq), assignment.substr(eq + 1));
}

void load_parameters(PlanetConfig& config, std::istream& in) {
    for_each_assignment(in, [&](std::string_view assignment) {
        if (assignment.starts_with(kViewerPrefix) || assignment.starts_with(kDeepPrefix)) return;
        set_parameter(config, assignment);
    });
}

void save_parameters(const PlanetConfig& config, std::ostream& out) {
    for (const ParameterInfo& p : list_parameters(config)) {
        out << p.name << " = " << p.value;
        if (!p.description.empty()) out << "  # " << p.description;
        out << '\n';
    }
}

}  // namespace sphorex::procgen
