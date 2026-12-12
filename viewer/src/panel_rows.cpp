// The rows of the status panel, section by section, and the bar of the view.
#include "camera.hpp"
#include "clock.hpp"
#include "panel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <utility>

namespace sphorex::viewer {

namespace {

/// Switches of a row start under the slider tracks.
constexpr float kSwitchX = kTrackX0;

using Format = std::function<std::string(double)>;

std::string fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

/// Slider text: the value, times `scale`, through a printf format.
Format fixed(const char* format, double scale = 1.0) {
    return [format, scale](double v) { return fmt(format, v * scale); };
}

/// A slider on one numeric field of the settings, rebuilt on release.
/// `group` returns the struct that holds the field and is called on const
/// and non-const settings alike (`[](auto& n) -> auto& { return n.x; }`);
/// `field` is a double or integer member of it (integers are truncated).
template <typename Group, typename Struct, typename Value>
Slider field_slider(const ViewSettings& settings, std::string label, double lo, double hi, double step, Group group,
                    Value Struct::*field, Format format) {
    return {std::move(label), lo, hi, step, static_cast<double>(group(settings).*field), false, std::move(format),
            [group, field](ViewSettings& n, double v) { group(n).*field = static_cast<Value>(v); }};
}

/// The slider, applied while dragging.
Slider live(Slider slider) {
    slider.live = true;
    return slider;
}

/// A slider on the display options: nothing is rebuilt.
Slider display_slider(std::string label, double lo, double hi, double step, double value, Format format,
                      std::function<void(DisplayOptions&, double)> set) {
    return {std::move(label), lo, hi, step, value, true, std::move(format), [](ViewSettings&, double) {},
            Slider::Target::Display, std::move(set)};
}

/// Adds the rows of the panel, section by section. The rows of a
/// folded section are left out (its header stays, with the switches placed
/// on it), and so are its sliders.
class PanelBuilder {
public:
    PanelBuilder(const ViewSettings& settings, const std::vector<Section>& open, PanelRows& out)
        : settings_(settings), open_(open), out_(out) {}

    void header(Section id, std::string title) {
        out_.rows.push_back({std::move(title), kAccent, static_cast<int>(id)});
        folded_ = std::ranges::find(open_, id) == open_.end();
        skipped_ = 0;
    }

    /// A line of text, through a printf format when there are arguments.
    template <typename... Args>
    void text(Color c, const char* f, Args... args) {
        if (skip()) return;
        if constexpr (sizeof...(args) == 0) {
            out_.rows.push_back({f, c});
        } else {
            char b[160];
            std::snprintf(b, sizeof b, f, args...);
            out_.rows.push_back({b, c});
        }
    }

    /// A label for the switches placed after it on its row.
    void labelled(const char* label) {
        if (!skip()) out_.rows.push_back({label, kText});
    }

    void slider(Slider s) {
        if (skip()) return;
        Rectangle rect = panel_row_rect(out_.rows.size());
        rect.x += 10.0f;
        rect.width -= 10.0f;
        s.place = {rect, float(kTrackX0), float(kTrackX1)};
        out_.rows.push_back({"", kText});
        out_.sliders.push_back(std::move(s));
    }

    /// A slider on one field of the settings (see field_slider).
    template <typename Group, typename Struct, typename Value>
    void param(std::string label, double lo, double hi, double step, Group group, Value Struct::*field,
               Format format) {
        if (folded_) {
            ++skipped_;
            return;
        }
        slider(field_slider(settings_, std::move(label), lo, hi, step, group, field, std::move(format)));
    }

    /// Places a switch on the last row, at x (or after the previous one).
    void sw(Toggle id, bool on, std::string label, int arg = 0, bool box = false, float x = -1.0f,
            std::string alt = {}) {
        if (folded_ && skipped_ > 0) return;  // on a row left out
        const Rectangle row = panel_row_rect(out_.rows.size() - 1);
        if (x >= 0.0f) next_x_ = x;
        const std::string shown = alt.empty() ? label : label + " / " + alt;
        const float text_w = box ? 0.0f : static_cast<float>(MeasureText(shown.c_str(), kFontSize)) + 8.0f;
        const float w = box ? static_cast<float>(kBoxSize) : static_cast<float>(kPillWidth) + 6.0f + text_w;
        out_.switches.push_back({id, arg, on, std::move(label), box, {next_x_, row.y, w, row.height}, std::move(alt)});
        next_x_ += w + (box ? 5.0f : 14.0f);
    }

    /// Where the next switch goes.
    [[nodiscard]] float next_x() const { return next_x_; }

private:
    /// Counts a row left out when the section is folded.
    bool skip() {
        if (folded_) ++skipped_;
        return folded_;
    }

    const ViewSettings& settings_;
    const std::vector<Section>& open_;
    PanelRows& out_;
    bool folded_ = false;
    int skipped_ = 0;  ///< rows left out since the header
    float next_x_ = 0.0f;
};

/// Where the slider fields live in the settings (see field_slider).
constexpr auto in_view = [](auto& n) -> auto& { return n; };
constexpr auto in_voxels = [](auto& n) -> auto& { return n.config.voxels; };
constexpr auto in_tectonics = [](auto& n) -> auto& { return n.config.tectonics; };
constexpr auto in_relief = [](auto& n) -> auto& { return n.config.tectonics.relief; };
constexpr auto in_star = [](auto& n) -> auto& { return n.config.star_system; };
constexpr auto in_moon = [](auto& n) -> auto& { return n.config.moon; };
constexpr auto in_climate = [](auto& n) -> auto& { return n.config.climate; };
constexpr auto in_glacial = [](auto& n) -> auto& { return n.config.glacial; };
constexpr auto in_cycles = [](auto& n) -> auto& { return n.config.glacial.cycles; };
constexpr auto in_rain = [](auto& n) -> auto& { return n.config.precipitation; };
constexpr auto in_clouds = [](auto& n) -> auto& { return n.config.clouds; };
constexpr auto in_rivers = [](auto& n) -> auto& { return n.config.rivers; };

void add_view_rows(PanelBuilder& b, const PanelView& view) {
    const ViewSettings& s = view.settings;
    using V = ViewSettings;
    char title[64];
    std::snprintf(title, sizeof title, "SPHOREX VIEWER                       %d fps", GetFPS());
    b.header(Section::View, title);
    b.param("depth n", 0, kMaxDepth, 1, in_view, &V::depth, fixed("%.0f"));
    b.param("shells M", 1, double(kMaxShells), 1, in_view, &V::num_shells, fixed("%.0f"));
    b.labelled("radial mode");
    b.sw(Toggle::RadialMode, s.radial_mode == RadialMode::Linear, to_string(RadialMode::ConstantVolume), 0, false,
         kSwitchX, to_string(RadialMode::Linear));
    b.param(s.planet ? "relief r_min" : "r_min", s.planet ? 0.3 : 0.0, 0.95, 0.01, in_view, &V::r_min,
            fixed("%.2f"));
    b.text(kDim, "cells          48 x 2^%d x %u = %zu", s.depth, s.num_shells, view.scene.total_cells);
    b.text(kDim, "visible        %zu cells, %zu tris", view.scene.cells.size(), view.scene.triangle_count());
    b.param("tessellation", 1, 8, 1, in_view, &V::tessellation, fixed("%.0f"));
    if (view.scene.tessellation_used < s.tessellation) {
        b.text(kAccent, "drawn at %d: more would not show or fit", view.scene.tessellation_used);
    }
    b.slider(live(field_slider(s, "explode", 0, 3, 0.05, in_view, &V::explode, fixed("%.2f"))));
    b.slider(live(field_slider(s, "shrink", 0.05, 1, 0.05, in_view, &V::shrink, fixed("%.2f"))));
    b.text(kText, "colour         %s  [C K P]", to_string(s.color_mode));
    b.labelled("octants");
    for (int o = 0; o < 8; ++o) {
        b.sw(Toggle::Octant, ((s.octant_mask >> o) & 1u) != 0, std::string(1, static_cast<char>('1' + o)), o, true,
             o == 0 ? kSwitchX : -1.0f);
    }
    b.sw(Toggle::AllOctants, s.octant_mask == 0xFF, "all", 0, false, b.next_x() + 6.0f);
    b.text(kText, "cut            %s  [H]", to_string(s.cut));
    b.slider(live(field_slider(s, "shell filter", -1, double(s.num_shells) - 1, 1, in_view, &V::shell_filter,
                               [](double v) { return v < 0 ? std::string("all") : "only " + fmt("%.0f", v); })));
    b.labelled("show");
    b.sw(Toggle::Edges, view.display.edges, "edges", 0, false, kSwitchX - 60.0f);
    b.sw(Toggle::Faces, view.display.faces, "faces");
    b.sw(Toggle::Axes, view.display.axes, "axes");
    if (view.edges_hidden && view.display.edges) b.text(kAccent, "edges hidden: too many segments");
}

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
        return fmt("%.0f%%", v * 100.0) + fmt(" (got %.0f%%)", pp->continental_fraction() * 100.0);
    });
    // The sea moves in whole shells and keeps the terrain (cheap: live).
    const bool by_fraction = s.config.voxels.sea.mode == terrain::SeaLevel::Mode::OceanFraction;
    b.slider({by_fraction ? "sea (ocean %)" : "sea (km)", 0, double(planet.grid().layers().num_shells()), 1,
              double(planet.sea_shells()), true,
              [pp](double v) {
                  const auto k = static_cast<std::uint32_t>(v);
                  return fmt("%.2f km", pp->boundary_elevation_km(k)) +
                         fmt("  ocean %.0f%%", pp->flooded_fraction(k) * 100.0);
              },
              [pp, by_fraction](ViewSettings& n, double v) {
                  const auto k = static_cast<std::uint32_t>(v);
                  n.config.voxels.sea = by_fraction ? terrain::SeaLevel::ocean_fraction(pp->flooded_fraction(k))
                                                    : terrain::SeaLevel::at_elevation(pp->boundary_elevation_km(k));
              }});
    b.labelled("sea in");
    b.sw(Toggle::SeaMode, by_fraction, "km", 0, false, kSwitchX, "ocean %");
    b.labelled("water");
    b.sw(Toggle::Water, s.show_water, s.show_water ? "shown" : "hidden", 0, false, kSwitchX);
    b.text(kDim, "relief         %.1f .. %.1f km%s, %.2f km/shell", planet.min_elevation_km(),
           planet.max_elevation_km(), s.config.voxels.fit_elevation_range ? " (fit)" : "", planet.km_per_shell());
    b.param("equalization", 0, 1, 0.05, in_voxels, &terrain::VoxelPlanetParams::equalization, fixed("%.2f"));
    b.param("sky", 0, 30, 1, in_voxels, &terrain::VoxelPlanetParams::sky_km, fixed("%.0f km over the highest peak"));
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

/// The climate and the model behind it.
void add_climate_rows(PanelBuilder& b, const PanelView& view, const climate::ClimateMap& m) {
    b.header(Section::Climate, "CLIMATE  (energy balance, land and sea)");
    b.text(kDim, "now            mean %.1f C, ice %.0f%% of the surface", m.global_mean_temperature(view.time_days),
           100.0 * m.ice_area(view.time_days));
    // Seasonal range at mid-latitudes: continentality.
    double land = 0.0, sea = 0.0, nl = 0.0, ns = 0.0;
    for (std::size_t i = 0; i < m.cell_count(); ++i) {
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
    const climate::GlacialParams& gp = view.settings.config.glacial;
    b.header(Section::IceAge, "ICE AGE");
    // One climate per glacial step; going forward continues the previous
    // run, going back starts again.
    b.param("ice age", 0, 120, std::max(0.1, gp.step_years / 1000.0), in_view, &ViewSettings::glacial_kyr,
            [](double v) { return v > 0.0 ? fmt("%.0f kyr of orbital cycles", v) : std::string("off"); });
    if (const climate::Glaciation* g = view.scene.glaciation.get()) {
        const star::StarSystemParams& o = g->star_params();
        b.text(kDim, "orbit then     obliquity %.2f deg, e %.3f, axis %.0f deg", o.obliquity_deg, o.eccentricity,
               o.axis_azimuth_deg);
        b.text(kDim, "ice sheets     %.1f%% of the surface, sea level %+.0f m", 100.0 * g->ice_sheet_area(),
               g->sea_level_change_m());
        // The sea moves in whole shells: where the coast actually is.
        b.text(kDim, "coast          %.2f km (%+.0f m)", view.scene.planet->sea_level_km(),
               1000.0 * (view.scene.planet->sea_level_km() - g->planet()->sea_level_km()));
        // The range over the run: how deep the ice age went.
        double lo = 0.0;
        for (const climate::Glaciation::Record& r : g->history()) lo = std::min(lo, r.sea_level_change_m);
        b.text(kDim, "lowest sea     %+.0f m in %.0f kyr", lo, g->years() / 1000.0);
    } else {
        b.text(kDim, "               (off: the sliders below apply once it runs)");
    }
    // Ice sheets and orbital cycles: the ice age runs again from the start.
    using G = climate::GlacialParams;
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
    for (std::size_t i = 0; i < m.cell_count(); ++i) cover += m.cell_area(i) * field[i];
    b.text(kDim, "clouds         %.0f%% of the sky now, %.0f%% over the year", 100.0 * cover,
           100.0 * pr.global_cloud_cover());
    const auto& genera = view.scene.cloud_layer.genera;
    const std::uint32_t cloudy = std::accumulate(genera.begin(), genera.end(), 0u);
    if (view.display.clouds && cloudy > 0) {
        // The most common genera of the clouds shown, two rows of four.
        std::array<std::size_t, climate::kCloudGenusCount> order{};
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t c) { return genera[a] > genera[c]; });
        std::string row;
        int listed = 0;
        for (const std::size_t g : order) {
            if (genera[g] == 0 || listed == 8) break;
            char item[16];
            std::snprintf(item, sizeof item, "%s %.0f%%  ", climate::abbreviation(static_cast<climate::CloudGenus>(g)),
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
    using K = climate::CloudParams;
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
    b.param("snow below", -5, 5, 0.5, in_rain, &P::snow_temperature_c, fixed("%.1f C"));
    b.param("melt", 0, 10, 0.5, in_rain, &P::melt_mm_per_degree_day, fixed("%.1f mm/day per K"));
    b.text(kDim, "model:");
    b.param("rain spin-up", 1, 10, 1, in_rain, &P::spinup_years,
            [](double v) { return fmt("%.0f year", v) + (v > 1.0 ? "s" : ""); });
}

/// Rivers and lakes: what they carry and the sliders of the river model.
void add_river_rows(PanelBuilder& b, const PanelView& view, const climate::Rivers& rv) {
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
    using W = climate::RiverParams;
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

void add_help_rows(PanelBuilder& b, const PanelView& view) {
    b.header(Section::Help, "HELP");
    b.text(kDim, "sliders: drag, or mouse wheel for one step");
    b.text(kDim, "switches: click   colour [C K P], cut [H]");
    b.text(kDim, "F5 save planet.params, F12 screenshot");
    if (view.settings.planet) b.text(kDim, "T stop / restart the time");
    b.text(kDim, "mouse: L-drag/R-drag rotate, wheel zoom (orbit)");
    b.text(kDim, "click: select cell (empty = clear)");
    if (view.settings.planet) b.text(kDim, "click from orbit: also stand on the cell");
    b.text(kDim, "arrows rotate, PgUp/PgDn zoom");
    b.text(kDim, "Space reset camera, Backspace unselect, Esc quit");
    if (view.settings.planet) b.text(kDim, "M follow the moon (orbit: beside the planet)");
    if (view.settings.planet) b.text(kDim, "N music of the seasons (assets/music) on / off");
    if (view.settings.planet) b.text(kDim, "surface: WASD walk, Shift run, Space jump, wheel zoom, Esc orbit");
    b.text(kDim, "headers: click to fold / unfold a section");
}

}  // namespace

PanelRows build_panel_rows(const PanelView& view, const std::vector<Section>& open) {
    PanelRows out;
    PanelBuilder b(view.settings, open, out);
    const Scene& scene = view.scene;
    add_view_rows(b, view);
    if (view.settings.planet && scene.planet) {
        add_planet_rows(b, view);
        add_tectonics_rows(b, view);
        add_relief_rows(b);
        if (scene.star_system) add_star_rows(b, view, *scene.star_system);
        if (scene.star_system) add_moon_rows(b, view, scene);
        if (scene.climate) add_climate_rows(b, view, scene.climate.map());
        if (scene.climate) add_ice_age_rows(b, view);
        if (scene.climate) add_weather_rows(b, view, scene.climate.map(), scene.climate.precipitation());
        if (const climate::Rivers* rv = scene.rivers.get()) add_river_rows(b, view, *rv);
        if (scene.star_system) add_surface_rows(b, view);
    } else {
        b.header(Section::Planet, "PLANET");
        b.sw(Toggle::Planet, false, "off", 0, false, kSwitchX);
    }
    add_help_rows(b, view);
    return out;
}

int bar_height(const PanelView& view) {
    return view.settings.planet && view.scene.star_system ? kBarHeight + kLineHeight : kBarHeight;
}

void add_control_bar(PanelRows& out, const PanelView& view, int screen_width, int screen_height) {
    constexpr float kTrack = 150.0f;
    constexpr float kPadding = 12.0f;
    constexpr float kGap = 24.0f;  // between the sliders
    struct Item {
        Slider slider;
        float label_width;
        float value_width;  // room for the longest value, so that nothing moves
    };
    std::vector<Item> items;
    items.push_back({{"zoom", 0, 100, 0.5, view.zoom_percent, true,
                      [](double v) {
                          OrbitCamera c;
                          c.set_zoom_percent(v);
                          return fmt("%.0f%%", v) + fmt("  (distance %.2f)", static_cast<double>(c.distance));
                      },
                      [](ViewSettings&, double) {}, Slider::Target::Zoom},
                     60.0f, 215.0f});
    if (view.settings.planet && view.scene.star_system) {
        items.push_back({{"time speed", 0, TimeSpeed::kMaxPosition, 1, view.time_speed, true,
                          [](double v) { return TimeSpeed::format(v); }, [](ViewSettings&, double) {},
                          Slider::Target::TimeSpeed},
                         112.0f, 125.0f});
    }

    // The switch of the camera, before them: the bar is only seen from orbit.
    Switch camera{Toggle::SurfaceCamera, 0, false, "orbit", false, {}, "surface camera", true};
    const bool has_camera = view.settings.planet && view.scene.planet;
    const float camera_width = static_cast<float>(kPillWidth + 6 + MeasureText("orbit / surface camera", kFontSize) + 8);

    // And that of the constellations, over the far stars, which come with the planet.
    Switch stars{Toggle::Constellations, 0, view.display.constellations, "constellations", false, {}, {}, true};
    const float stars_width = static_cast<float>(kPillWidth + 6 + MeasureText("constellations", kFontSize) + 8);

    // Over them, the calendar and the switch of the music.
    const bool has_calendar = view.settings.planet && view.scene.star_system;
    Switch music{Toggle::Music, 0, view.display.music, "music", false, {}, {}, true};
    const float music_width = static_cast<float>(kPillWidth + 6 + MeasureText("music", kFontSize) + 8);
    if (has_calendar) out.calendar = format_calendar(calendar_date(*view.scene.star_system, view.time_days, view.place));
    // Room for the longest date, so that the bar does not change its width.
    const float calendar_width =
        has_calendar ? static_cast<float>(MeasureText("year 0000   month 12, day 30   00:00   autumn (north)   at 90.0 N, 180.0 W", kFontSize))
                     : 0.0f;

    float width = 2.0f * kPadding + kGap * static_cast<float>(items.size() - 1);
    if (has_camera) width += camera_width + stars_width + 2.0f * kGap;
    for (const Item& item : items) width += item.label_width + kTrack + item.value_width;
    if (has_calendar) width = std::max(width, 2.0f * kPadding + calendar_width + kGap + music_width);
    const int height = bar_height(view);
    out.bar = {std::max(0.0f, std::floor((static_cast<float>(screen_width) - width) * 0.5f)),
               static_cast<float>(screen_height - kMargin - height), width, static_cast<float>(height)};
    float x = out.bar.x + kPadding;
    if (has_calendar) {
        out.calendar_at = {x, out.bar.y + 8.0f};
        music.rect = {out.bar.x + width - kPadding - music_width, out.bar.y + 8.0f, music_width,
                      static_cast<float>(kLineHeight)};
        out.switches.push_back(std::move(music));
    }
    // The controls, on the last line.
    const float line = out.bar.y + static_cast<float>(height - kBarHeight) + 8.0f;
    if (has_camera) {
        camera.rect = {x, line, camera_width, static_cast<float>(kLineHeight)};
        out.switches.push_back(std::move(camera));
        x += camera_width + kGap;
        stars.rect = {x, line, stars_width, static_cast<float>(kLineHeight)};
        out.switches.push_back(std::move(stars));
        x += stars_width + kGap;
    }
    for (Item& item : items) {
        const float w = item.label_width + kTrack + item.value_width;
        const float track = x + item.label_width;
        item.slider.place = {{x, line, w, static_cast<float>(kLineHeight)}, track, track + kTrack, true};
        out.sliders.push_back(std::move(item.slider));
        x += w + kGap;
    }
}

}  // namespace sphorex::viewer
