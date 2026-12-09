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
            // Switch mode keeping the sea of the settings where it is (not
            // the lower one of an ice age).
            if (const procgen::VoxelPlanet& sea = scene_.glaciation ? *scene_.glaciation->planet() : *scene_.planet;
                next.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction) {
                next.config.voxels.sea = procgen::SeaLevel::at_elevation(sea.sea_level_km());
                apply(next, "sea level by elevation (km)");
            } else {
                next.config.voxels.sea = procgen::SeaLevel::ocean_fraction(sea.ocean_fraction());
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
            next.show_rivers = !next.show_rivers;
            apply(next, next.show_rivers ? "rivers shown" : "rivers hidden");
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

bool ViewerApp::section_open(Section id) const { return std::ranges::find(opened_, id) != opened_.end(); }

void ViewerApp::toggle_section(Section id) {
    if (section_open(id)) std::erase(opened_, id);
    else opened_.push_back(id);
    fit_panel();
}

void ViewerApp::fit_panel() {
    panel_ = build_panel();
    while (opened_.size() > 1) {
        const int bottom = kPanelY + static_cast<int>(panel_.rows.size()) * kLineHeight + 16;
        if (bottom <= GetScreenHeight() - 10) return;
        opened_.erase(opened_.begin());
        panel_ = build_panel();
    }
}

std::string ViewerApp::fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

ViewerApp::Format ViewerApp::fixed(const char* format, double scale) {
    return [format, scale](double v) { return fmt(format, v * scale); };
}

template <typename Group, typename Struct, typename Value>
ViewerApp::Slider ViewerApp::field_slider(const ViewSettings& settings, std::string label, double lo, double hi,
                                          double step, Group group, Value Struct::*field, Format format) {
    return {std::move(label), lo, hi, step, static_cast<double>(group(settings).*field), false, std::move(format),
            [group, field](ViewSettings& n, double v) { group(n).*field = static_cast<Value>(v); }};
}

ViewerApp::Slider ViewerApp::live(Slider slider) {
    slider.live = true;
    return slider;
}

/// Adds the rows of the status panel, section by section. The rows of a
/// folded section are left out (its header stays, with the switches placed
/// on it), and so are its sliders.
class ViewerApp::PanelBuilder {
public:
    PanelBuilder(const ViewerApp& app, Panel& out) : app_(app), out_(out) {}

    void header(Section id, std::string title) {
        out_.rows.push_back({std::move(title), kAccent, -1, static_cast<int>(id)});
        folded_ = !app_.section_open(id);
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
        out_.rows.push_back({"", kText, static_cast<int>(out_.sliders.size())});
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
        slider(field_slider(app_.settings_, std::move(label), lo, hi, step, group, field, std::move(format)));
    }

    /// Places a switch on the last row, at x (or after the previous one).
    void sw(Toggle id, bool on, std::string label, int arg = 0, bool box = false, float x = -1.0f,
            std::string alt = {}) {
        if (folded_ && skipped_ > 0) return;  // on a row left out
        const Rectangle row = row_rect(out_.rows.size() - 1);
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

    const ViewerApp& app_;
    Panel& out_;
    bool folded_ = false;
    int skipped_ = 0;  ///< rows left out since the header
    float next_x_ = 0.0f;
};

namespace {

/// Where the slider fields live in the settings (see field_slider).
constexpr auto in_view = [](auto& n) -> auto& { return n; };
constexpr auto in_voxels = [](auto& n) -> auto& { return n.config.voxels; };
constexpr auto in_tectonics = [](auto& n) -> auto& { return n.config.tectonics; };
constexpr auto in_relief = [](auto& n) -> auto& { return n.config.tectonics.relief; };
constexpr auto in_star = [](auto& n) -> auto& { return n.config.star_system; };
constexpr auto in_climate = [](auto& n) -> auto& { return n.config.climate; };
constexpr auto in_glacial = [](auto& n) -> auto& { return n.config.glacial; };
constexpr auto in_cycles = [](auto& n) -> auto& { return n.config.glacial.cycles; };
constexpr auto in_rain = [](auto& n) -> auto& { return n.config.precipitation; };
constexpr auto in_clouds = [](auto& n) -> auto& { return n.config.clouds; };
constexpr auto in_rivers = [](auto& n) -> auto& { return n.config.rivers; };

}  // namespace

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
    // The panel as drawn (it is only rebuilt by fit_panel(), and a call to it
    // here is followed by a return).
    const Panel& p = panel_;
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
        for (const Slider& sl : p.sliders) {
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
            active_slider_ = p.sliders[static_cast<std::size_t>(i)].label;
            drag_value_ = p.sliders[static_cast<std::size_t>(i)].value;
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
            const Slider& sl = p.sliders[static_cast<std::size_t>(i)];
            const double v = sl.snap(sl.value + (wheel > 0.0f ? sl.step : -sl.step));
            if (v != sl.value) apply_slider(sl, v);
            return true;
        }
    }
    return CheckCollisionPointRec(mouse, panel_rect) && wheel != 0.0f;
}

ViewerApp::Panel ViewerApp::build_panel() const {
    Panel out;
    PanelBuilder b(*this, out);
    add_view_rows(b);
    if (settings_.planet && scene_.planet) {
        add_planet_rows(b);
        if (scene_.star_system) add_star_rows(b, *scene_.star_system);
        if (scene_.climate) add_climate_rows(b, *scene_.climate);
        if (scene_.climate) add_ice_age_rows(b);
        if (scene_.climate && scene_.precipitation) add_weather_rows(b, *scene_.climate, *scene_.precipitation);
        if (const procgen::Rivers* rv = scene_.rivers.get()) add_river_rows(b, *rv);
    } else {
        b.header(Section::Planet, "PLANET");
        b.sw(Toggle::Planet, false, "off", 0, false, kSwitchX);
    }
    add_help_rows(b);
    return out;
}

void ViewerApp::add_view_rows(PanelBuilder& b) const {
    const ViewSettings& s = settings_;
    using V = ViewSettings;
    char title[64];
    std::snprintf(title, sizeof title, "SPHOREX VIEWER                       %d fps", GetFPS());
    b.header(Section::View, title);
    b.slider({"zoom", 0, 100, 0.5, camera_.zoom_percent(), true,
              [](double v) {
                  OrbitCamera c;
                  c.set_zoom_percent(v);
                  return fmt("%.0f%%", v) + fmt("  (distance %.2f)", static_cast<double>(c.distance));
              },
              [](ViewSettings&, double) {}, Slider::Target::Zoom});
    b.param("depth n", 0, kMaxDepth, 1, in_view, &V::depth, fixed("%.0f"));
    b.param("shells M", 1, double(kMaxShells), 1, in_view, &V::num_shells, fixed("%.0f"));
    b.labelled("radial mode");
    b.sw(Toggle::RadialMode, s.radial_mode == RadialMode::Linear, to_string(RadialMode::ConstantVolume), 0, false,
         kSwitchX, to_string(RadialMode::Linear));
    b.param(s.planet ? "relief r_min" : "r_min", s.planet ? 0.3 : 0.0, 0.95, 0.01, in_view, &V::r_min,
            fixed("%.2f"));
    b.text(kDim, "cells          48 x 2^%d x %u = %zu", s.depth, s.num_shells, scene_.total_cells);
    b.text(kDim, "visible        %zu cells, %zu tris", scene_.cells.size(), scene_.triangle_count());
    b.param("tessellation", 1, 8, 1, in_view, &V::tessellation, fixed("%.0f"));
    if (scene_.tessellation_used < s.tessellation) {
        b.text(kAccent, "drawn at %d: more would not show or fit", scene_.tessellation_used);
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
    b.sw(Toggle::Edges, show_edges_, "edges", 0, false, kSwitchX - 60.0f);
    b.sw(Toggle::Faces, show_faces_, "faces");
    b.sw(Toggle::Axes, show_axes_, "axes");
    if (edges_hidden_ && show_edges_) b.text(kAccent, "edges hidden: too many segments");
}

void ViewerApp::add_planet_rows(PanelBuilder& b) const {
    const ViewSettings& s = settings_;
    // Captured by value: applying a slider replaces scene_.
    // The sea of the settings: in an ice age, the planet before its ice
    // sheets lowered the sea.
    const std::shared_ptr<const procgen::VoxelPlanet> pp =
        scene_.glaciation ? scene_.glaciation->planet() : scene_.planet;
    const procgen::VoxelPlanet& planet = *pp;
    const procgen::TectonicParams& t = s.config.tectonics;
    using T = procgen::TectonicParams;

    b.header(Section::Planet, "PLANET");
    b.sw(Toggle::Planet, true, "on", 0, false, kSwitchX);
    b.param("seed", 1, std::max(1000.0, double(t.seed)), 1, in_tectonics, &T::seed, fixed("%.0f"));
    b.param("plates", 2, std::max(64.0, double(t.plate_count)), 1, in_tectonics, &T::plate_count, fixed("%.0f"));
    b.param("continental", 0, 1, 0.01, in_tectonics, &T::continental_fraction, [pp](double v) {
        return fmt("%.0f%%", v * 100.0) + fmt(" (got %.0f%%)", pp->continental_fraction() * 100.0);
    });
    // The sea moves in whole shells and keeps the terrain (cheap: live).
    const bool by_fraction = s.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction;
    b.slider({by_fraction ? "sea (ocean %)" : "sea (km)", 0, double(planet.grid().layers().num_shells()), 1,
              double(planet.sea_shells()), true,
              [pp](double v) {
                  const auto k = static_cast<std::uint32_t>(v);
                  return fmt("%.2f km", pp->boundary_elevation_km(k)) +
                         fmt("  ocean %.0f%%", pp->flooded_fraction(k) * 100.0);
              },
              [pp, by_fraction](ViewSettings& n, double v) {
                  const auto k = static_cast<std::uint32_t>(v);
                  n.config.voxels.sea = by_fraction ? procgen::SeaLevel::ocean_fraction(pp->flooded_fraction(k))
                                                    : procgen::SeaLevel::at_elevation(pp->boundary_elevation_km(k));
              }});
    b.labelled("sea in");
    b.sw(Toggle::SeaMode, by_fraction, "km", 0, false, kSwitchX, "ocean %");
    b.labelled("water");
    b.sw(Toggle::Water, s.show_water, s.show_water ? "shown" : "hidden", 0, false, kSwitchX);
    b.text(kDim, "relief         %.1f .. %.1f km%s, %.2f km/shell", planet.min_elevation_km(),
           planet.max_elevation_km(), s.config.voxels.fit_elevation_range ? " (fit)" : "", planet.km_per_shell());
    b.param("equalization", 0, 1, 0.05, in_voxels, &procgen::VoxelPlanetParams::equalization, fixed("%.2f"));
    b.param("sky", 0, 30, 1, in_voxels, &procgen::VoxelPlanetParams::sky_km, fixed("%.0f km over the highest peak"));

    // Tectonics: the plates, their motion and the noise on the boundaries
    // and the terrain; the terrain (and the climate) is rebuilt.
    b.header(Section::Tectonics, "TECTONICS");
    b.text(kDim, "plates (all rebuild the terrain):");
    b.param("plate sizes", 0, 1, 0.05, in_tectonics, &T::plate_size_variation, fixed("%.2f (0 = alike)"));
    b.param("plate spread", 1, 32, 1, in_tectonics, &T::plate_center_candidates, fixed("%.0f"));
    b.param("radius", 1000, 20000, 100, in_tectonics, &T::planet_radius_km, fixed("%.0f km"));
    b.param("area samples", 1000, 100000, 1000, in_tectonics, &T::area_samples, fixed("%.0f"));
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
    b.param("relief speed", 0.1, 3, 0.05, in_tectonics, &T::reference_rate, fixed("%.2f gives full relief"));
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

    // Relief: every feature's shape; the terrain (and the climate) is rebuilt.
    using R = procgen::ReliefParams;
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

void ViewerApp::add_star_rows(PanelBuilder& b, const procgen::StarSystem& star) const {
    constexpr double kDeg = 180.0 / kPi;
    const procgen::StarSystemParams& p = star.params();
    const double year = star.year_days();
    const double year_index = std::floor(time_days_ / year);
    b.header(Section::Star, "STAR");
    b.labelled("light");
    b.sw(Toggle::StarLight, star_light_, "camera", 0, false, kSwitchX, "star");
    if (star_light_) {
        b.labelled("starlight");
        b.sw(Toggle::DailyMean, daily_mean_, "instant", 0, false, kSwitchX, "daily mean");
    }
    b.slider({"time speed", 0, TimeSpeed::kMaxPosition, 1, time_speed_, true,
              [](double v) { return TimeSpeed::format(v); }, [](ViewSettings&, double) {},
              Slider::Target::TimeSpeed});
    b.text(kDim, "date           year %.0f, day %.2f of %.1f", year_index + 1.0, time_days_ - year_index * year, year);
    const double sol = star.solar_day_hours();
    char day[48];
    if (std::isinf(sol)) std::snprintf(day, sizeof day, "tidally locked");
    else std::snprintf(day, sizeof day, "%.2f h", sol);
    b.text(kDim, "day            sidereal %.2f h, solar %s", p.sidereal_day_hours, day);
    b.text(kDim, "orbit          a %.2f AU, e %.3f, now %.3f AU", p.semi_major_axis_au, p.eccentricity,
           star.star_distance_au(time_days_));
    b.text(kDim, "axis           obliquity %.1f deg%s", p.obliquity_deg, p.obliquity_deg > 90.0 ? " (retrograde)" : "");
    b.text(kDim, "subsolar       lat %+.1f deg, %.0f W/m2", star.subsolar_latitude(time_days_) * kDeg,
           star.flux(time_days_));
    b.text(kDim, "daily mean     N pole %.0f, equator %.0f, S pole %.0f W/m2",
           star.daily_mean_irradiance(time_days_, 0.5 * kPi), star.daily_mean_irradiance(time_days_, 0.0),
           star.daily_mean_irradiance(time_days_, -0.5 * kPi));

    // Star, orbit and spin: the climate is rebuilt, the terrain is kept.
    using S = procgen::StarSystemParams;
    b.text(kDim, "star (rebuild the climate):");
    b.param("luminosity", 0.5, 1.6, 0.01, in_star, &S::star_luminosity_solar, fixed("%.2f solar"));
    b.param("star mass", 0.1, 3, 0.05, in_star, &S::star_mass_solar, fixed("%.2f solar masses"));
    b.param("distance", 0.3, 3, 0.01, in_star, &S::semi_major_axis_au, fixed("%.2f AU"));
    b.param("day length", 2, 240, 0.5, in_star, &S::sidereal_day_hours, fixed("%.1f h sidereal"));
    const bool random = settings_.config.star_system.random;
    b.labelled("orbit, spin");
    b.sw(Toggle::StarRandom, !random, "from seed", 0, false, kSwitchX, "set");
    if (random) {
        b.param("max eccentric.", 0, 0.5, 0.01, in_star, &S::max_eccentricity, fixed("%.2f (random up to)"));
        b.param("max obliquity", 0, 90, 1, in_star, &S::max_obliquity_deg, fixed("%.0f deg (random up to)"));
    } else {
        b.param("eccentricity", 0, 0.6, 0.005, in_star, &S::eccentricity, fixed("%.3f"));
        b.param("periapsis", 0, 359, 1, in_star, &S::periapsis_longitude_deg, fixed("%.0f deg"));
        b.param("start anomaly", 0, 359, 1, in_star, &S::mean_anomaly_deg, fixed("%.0f deg (0 = periapsis)"));
        b.param("obliquity", 0, 180, 0.5, in_star, &S::obliquity_deg,
                [](double v) { return fmt("%.1f deg", v) + (v > 90.0 ? " (retrograde)" : ""); });
        b.param("axis azimuth", 0, 359, 1, in_star, &S::axis_azimuth_deg, fixed("%.0f deg from periapsis"));
        b.param("rotation", 0, 359, 1, in_star, &S::rotation_deg, fixed("%.0f deg at t = 0"));
    }
}

void ViewerApp::add_climate_rows(PanelBuilder& b, const procgen::ClimateMap& m) const {
    b.header(Section::Climate, "CLIMATE  (energy balance, land and sea)");
    b.text(kDim, "now            mean %.1f C, ice %.0f%% of the surface", m.global_mean_temperature(time_days_),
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
    b.text(kDim, "seasons 25-55  land %.0f K, sea %.0f K (max - min)", nl > 0.0 ? land / nl : 0.0,
           ns > 0.0 ? sea / ns : 0.0);
    b.text(kDim, "year           mean %.1f C, ice all year %.0f%%", m.global_annual_mean_temperature(),
           100.0 * m.permanent_ice_area());
    b.text(kDim, "sea ice        %.0f%% of the surface now", 100.0 * m.sea_ice_area(time_days_));
    if (m.permanent_ice_area() > 0.999) b.text(kAccent, "snowball planet");
    if (!m.converged()) b.text(kAccent, "climate spin-up stopped after %d years", m.spinup_years());

    // Every climate slider rebuilds the climate (not the terrain).
    using C = procgen::ClimateParams;
    b.text(kDim, "radiation (all rebuild the climate):");
    b.param("greenhouse", 150, 230, 1, in_climate, &C::olr_a_wm2, [](double v) {
        const double usual = procgen::ClimateParams{}.olr_a_wm2;
        return fmt("A %.0f W/m2", v) + (v < usual ? " (stronger)" : v > usual ? " (weaker)" : "");
    });
    b.param("IR per K", 1, 4, 0.05, in_climate, &C::olr_b_wm2k, fixed("B %.2f W/m2/K"));
    b.param("heat transport", 0, 1.5, 0.02, in_climate, &C::diffusion_wm2k, fixed("D %.2f W/m2/K"));
    b.param("cloud ref.", 0, 1, 0.01, in_climate, &C::cloud_reference_cover, fixed("%.2f (in albedos)"));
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
    const procgen::ClimateParams& cp = settings_.config.climate;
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
    b.param("zonal bands", 16, 360, 2, in_climate, &C::bands, fixed("%.0f (start)"));
    b.param("max spin-up", 10, 2000, 10, in_climate, &C::max_spinup_years, fixed("%.0f years"));
    b.param("tolerance", 0.0002, 0.02, 0.0002, in_climate, &C::tolerance_k, fixed("%.4f K"));
}

void ViewerApp::add_ice_age_rows(PanelBuilder& b) const {
    const procgen::GlacialParams& gp = settings_.config.glacial;
    b.header(Section::IceAge, "ICE AGE");
    // One climate per glacial step; going forward continues the previous
    // run, going back starts again.
    b.param("ice age", 0, 120, std::max(0.1, gp.step_years / 1000.0), in_view, &ViewSettings::glacial_kyr,
            [](double v) { return v > 0.0 ? fmt("%.0f kyr of orbital cycles", v) : std::string("off"); });
    if (const procgen::Glaciation* g = scene_.glaciation.get()) {
        const procgen::StarSystemParams& o = g->star_params();
        b.text(kDim, "orbit then     obliquity %.2f deg, e %.3f, axis %.0f deg", o.obliquity_deg, o.eccentricity,
               o.axis_azimuth_deg);
        b.text(kDim, "ice sheets     %.1f%% of the surface, sea level %+.0f m", 100.0 * g->ice_sheet_area(),
               g->sea_level_change_m());
        // The sea moves in whole shells: where the coast actually is.
        b.text(kDim, "coast          %.2f km (%+.0f m)", scene_.planet->sea_level_km(),
               1000.0 * (scene_.planet->sea_level_km() - g->planet()->sea_level_km()));
        // The range over the run: how deep the ice age went.
        double lo = 0.0;
        for (const procgen::Glaciation::Record& r : g->history()) lo = std::min(lo, r.sea_level_change_m);
        b.text(kDim, "lowest sea     %+.0f m in %.0f kyr", lo, g->years() / 1000.0);
    } else {
        b.text(kDim, "               (off: the sliders below apply once it runs)");
    }
    // Ice sheets and orbital cycles: the ice age runs again from the start.
    using G = procgen::GlacialParams;
    b.text(kDim, "ice sheets (the run starts again):");
    b.labelled("snow from");
    b.sw(Toggle::IceSnow, gp.snowfall_from_precipitation, "formula", 0, false, kSwitchX, "rain model");
    if (!gp.snowfall_from_precipitation) {
        b.param("snowfall", 0, 2, 0.05, in_glacial, &G::snowfall_m_per_year, fixed("%.2f m ice/yr at 0 C"));
        b.param("snow per K", 0, 0.15, 0.005, in_glacial, &G::snowfall_per_k, fixed("%.1f%% per K", 100.0));
    }
    b.param("glacial step", 100, 5000, 100, in_glacial, &G::step_years, fixed("%.0f years per climate"));
    b.param("ice melt", 0, 0.02, 0.0005, in_glacial, &G::melt_m_per_degree_day, fixed("%.1f mm/day per K", 1000.0));
    b.param("thickest ice", 500, 5000, 100, in_glacial, &G::max_ice_m, fixed("%.0f m"));
    b.param("ice flow", 0, 1, 0.01, in_glacial, &G::ice_flow_per_kyr, fixed("%.0f%% of a step per kyr", 100.0));
    using O = procgen::OrbitalCycleParams;
    b.text(kDim, "orbital cycles:");
    b.param("precession", 0, 60, 1, in_cycles, &O::precession_kyr,
            [](double v) { return v > 0.0 ? fmt("%.0f kyr per turn", v) : std::string("off"); });
    b.param("obliquity +-", 0, 5, 0.1, in_cycles, &O::obliquity_amplitude_deg, fixed("%.1f deg"));
    b.param("obliq. period", 10, 120, 1, in_cycles, &O::obliquity_kyr, fixed("%.0f kyr"));
    b.param("eccentric. +-", 0, 0.06, 0.002, in_cycles, &O::eccentricity_amplitude, fixed("%.3f"));
    b.param("ecc. period", 20, 400, 10, in_cycles, &O::eccentricity_kyr, fixed("%.0f kyr"));
}

void ViewerApp::add_weather_rows(PanelBuilder& b, const procgen::ClimateMap& m,
                                 const procgen::Precipitation& pr) const {
    b.header(Section::Weather, "WEATHER");
    b.sw(Toggle::Clouds, show_clouds_, show_clouds_ ? "clouds shown" : "clouds hidden", 0, false, kSwitchX);
    if (show_clouds_ && !clouds_fit(settings_)) b.text(kDim, "clouds         (not over a cut or exploded planet)");
    b.text(kDim, "rain           %.2f m/yr (land %.2f, sea %.2f)", pr.global_precipitation_m(),
           pr.land_precipitation_m(), pr.sea_precipitation_m());
    int k = static_cast<int>(std::floor(time_days_ / pr.year_days() * pr.samples_per_year()));
    k = ((k % pr.samples_per_year()) + pr.samples_per_year()) % pr.samples_per_year();
    b.text(kDim, "rain belt      thermal equator at %+.1f deg now", pr.thermal_equator(k) * 180.0 / kPi);
    b.text(kDim, "Hadley cells   to %.0f deg from it (spin-adjusted)", pr.hadley_edge_deg());
    double cover = 0.0;
    const std::vector<double> field = pr.cloud_cover_field(time_days_);
    for (std::size_t i = 0; i < m.cell_count(); ++i) cover += m.cell_area(i) * field[i];
    b.text(kDim, "clouds         %.0f%% of the sky now, %.0f%% over the year", 100.0 * cover,
           100.0 * pr.global_cloud_cover());
    if (m.has_clouds()) {
        b.text(kDim, "cloud effect   shade %+.1f, greenhouse %+.1f W/m2", -m.cloud_shade_wm2(),
               m.cloud_greenhouse_wm2());
    }
    if (TimeSpeed::days_per_second(time_speed_) > kWeatherDaysPerSecond) {
        b.text(kDim, "               (cloud pattern held still: time too fast)");
    }
    // Winds, rain and clouds rebuild the climate (it is solved under its
    // clouds); the looks of the clouds only redraw them.
    using P = procgen::PrecipitationParams;
    b.text(kDim, "winds and rain (rebuild the climate):");
    b.param("Hadley edge", 15, 60, 1, in_rain, &P::hadley_edge_deg, fixed("%.0f deg (desert belts)"));
    b.param("wind", 2, 20, 0.5, in_rain, &P::wind_speed_ms, fixed("%.1f m/s"));
    b.param("monsoon", 0, 0.15, 0.005, in_rain, &P::thermal_pressure_per_k, fixed("%.3f per K"));
    b.param("condensation", 0.5, 1, 0.01, in_rain, &P::condensation_humidity, fixed("at %.0f%% humidity", 100.0));
    b.param("rain from", 0.05, 1, 0.05, in_rain, &P::autoconversion_mm, fixed("%.2f mm cloud water"));
    b.param("cloud feedback", 0, 3, 1, in_rain, &P::feedback_passes,
            [](double v) { return v > 0.0 ? fmt("%.0f pass", v) + (v > 1.0 ? "es" : "") : std::string("off"); });
    using K = procgen::CloudParams;
    b.text(kDim, "looks of the clouds:");
    b.param("cloud size", 500, 6000, 100, in_clouds, &K::scale_km, fixed("%.0f km"));
    b.param("cloud detail", 1, 12, 1, in_clouds, &K::octaves,
            [](double v) { return fmt("%.0f octave", v) + (v > 1.0 ? "s" : "") + " of noise"; });
    b.param("cloud life", 6, 240, 6, in_clouds, &K::lifetime_hours, fixed("%.0f hours"));
    b.param("cloud edges", 0.05, 1, 0.05, in_clouds, &K::softness,
            [](double v) { return fmt("%.2f", v) + (v < 0.2 ? " (sharp)" : v > 0.6 ? " (soft)" : ""); });
    b.param("cloud water", 0.05, 1, 0.05, in_clouds, &K::water_content_g_m3, fixed("%.2f g/m3 (thinner = taller)"));
    b.param("tropopause", 4, 20, 0.5, in_clouds, &K::tropopause_km, fixed("%.1f km over the sea"));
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
    b.param("cloud level", 0, 10, 0.5, in_rain, &P::cloud_level_km, fixed("wind at %.1f km moves the water"));
    b.param("mixing", 0, 1e7, 1e5, in_rain, &P::mixing_m2_per_s, fixed("%.1f million m2/s", 1e-6));
    b.text(kDim, "vapour:");
    b.param("vapour at 0 C", 2, 30, 0.5, in_rain, &P::vapor_at_0c_mm, fixed("%.1f mm saturated"));
    b.param("vapour per K", 0, 0.12, 0.005, in_rain, &P::vapor_per_k, fixed("%.1f%% per K", 100.0));
    b.param("sea evap.", 0.5, 20, 0.5, in_rain, &P::evaporation_days, fixed("%.1f days to saturate"));
    b.param("soil water", 10, 500, 10, in_rain, &P::soil_capacity_mm, fixed("%.0f mm"));
    b.text(kDim, "clouds and rain:");
    b.param("condens. time", 1, 48, 1, in_rain, &P::condensation_hours, fixed("%.0f hours"));
    b.param("lifted layer", 0, 3, 0.1, in_rain, &P::boundary_layer_km, fixed("%.1f km"));
    b.param("vapour height", 0.5, 6, 0.1, in_rain, &P::moisture_scale_km, fixed("%.1f km scale"));
    b.param("cloud decay", 1, 72, 1, in_rain, &P::cloud_dissipation_hours, fixed("%.0f hours in dry air"));
    b.param("rain time", 0.5, 24, 0.5, in_rain, &P::precipitation_hours, fixed("%.1f hours"));
    b.param("cloud cover", 0.05, 2, 0.05, in_rain, &P::cloud_cover_mm, fixed("%.2f mm hides 63%%"));
    b.text(kDim, "model:");
    b.param("rain radius", 1000, 20000, 100, in_rain, &P::planet_radius_km, fixed("%.0f km"));
    b.param("rain spin-up", 1, 10, 1, in_rain, &P::spinup_years,
            [](double v) { return fmt("%.0f year", v) + (v > 1.0 ? "s" : ""); });
}

void ViewerApp::add_river_rows(PanelBuilder& b, const procgen::Rivers& rv) const {
    b.header(Section::Rivers, "RIVERS");
    const bool shown = settings_.show_rivers;
    b.sw(Toggle::Rivers, shown, shown ? "shown" : "hidden", 0, false, kSwitchX);
    if (shown && settings_.depth < kRiverMinDepth) b.text(kDim, "               (from depth n %d)", kRiverMinDepth);
    b.text(kDim, "network        %zu river and %zu lake columns", rv.river_columns(), rv.lake_columns());
    b.text(kDim, "least flow     %.0f m3/s at this depth", rv.min_discharge_m3s());
    b.text(kDim, "to the sea     %.0f thousand m3/s, %.0f%% of the land", rv.discharge_to_sea_m3s() / 1000.0,
           100.0 * rv.exorheic_land_share());
    b.text(kDim, "largest        %.0f thousand m3/s", rv.max_discharge_m3s() / 1000.0);
    // Only the rivers are rebuilt (the climate is kept).
    using W = procgen::RiverParams;
    b.param("rivers from", 100, 5000, 100, in_rivers, &W::river_min_discharge_m3s, fixed("%.0f m3/s at n 12"));
    b.param("snow below", -5, 5, 0.5, in_rivers, &W::snow_temperature_c, fixed("%.1f C"));
    b.param("snowmelt", 0, 10, 0.5, in_rivers, &W::melt_mm_per_degree_day, fixed("%.1f mm/day per K"));
    b.param("evaporation", 0.05, 0.5, 0.01, in_rivers, &W::pet_mm_per_day_per_k, fixed("%.2f mm/day per K"));
    b.param("Budyko w", 1.5, 5, 0.1, in_rivers, &W::budyko_omega, [](double v) {
        return fmt("%.1f", v) + (v > 3.5 ? " (thirsty land)" : v < 2.0 ? " (wet land)" : "");
    });
    b.param("baseflow", 0, 1, 0.05, in_rivers, &W::baseflow_share, fixed("%.0f%% of runoff", 100.0));
    b.param("lakes from", 0, 500, 10, in_rivers, &W::lake_min_depth_m, fixed("%.0f m deep"));
    b.param("lake evap.", 0, 3, 0.1, in_rivers, &W::lake_evaporation_scale, fixed("%.1f x potential"));
}

void ViewerApp::add_help_rows(PanelBuilder& b) const {
    b.header(Section::Help, "HELP");
    b.text(kDim, "sliders: drag, or mouse wheel for one step");
    b.text(kDim, "switches: click   colour [C K P], cut [H]");
    b.text(kDim, "F5 save planet.params, F12 screenshot");
    if (settings_.planet) b.text(kDim, "T stop / restart the time");
    b.text(kDim, "mouse: L-drag/R-drag rotate, wheel zoom");
    b.text(kDim, "click: select cell (empty = clear)");
    b.text(kDim, "arrows rotate, PgUp/PgDn zoom");
    b.text(kDim, "Space reset camera, Backspace unselect, Esc quit");
    b.text(kDim, "headers: click to fold / unfold a section");
}

void ViewerApp::draw_status_panel() const {
    const Panel& p = panel_;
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
            const bool open = section_open(static_cast<Section>(rows[r].section));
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
        const Slider& sl = p.sliders[static_cast<std::size_t>(rows[r].slider)];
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
