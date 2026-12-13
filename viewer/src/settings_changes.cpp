#include "settings_changes.hpp"

#include <cstdint>
#include <cstdio>
#include <utility>

namespace sphorex::viewer {

namespace {

SettingsChange colored(ViewSettings next, ColorMode mode) {
    next.color_mode = mode;
    return {std::move(next), std::string("colour: ") + to_string(mode)};
}

}  // namespace

std::optional<SettingsChange> toggle_setting(const ViewSettings& settings, const Scene& scene,
                                             const ViewSettings& grid, Toggle id, int arg) {
    ViewSettings next = settings;
    switch (id) {
        case Toggle::RadialMode:
            next.radial_mode = next.radial_mode == RadialMode::Linear ? RadialMode::ConstantVolume : RadialMode::Linear;
            return SettingsChange{next, std::string("radial mode: ") + to_string(next.radial_mode)};
        case Toggle::Octant: {
            next.octant_mask = static_cast<std::uint8_t>(next.octant_mask ^ (1u << arg));
            char text[64];
            std::snprintf(text, sizeof text, "octant %d %s", arg + 1, ((next.octant_mask >> arg) & 1u) ? "shown" : "hidden");
            return SettingsChange{next, text};
        }
        case Toggle::AllOctants:
            next.octant_mask = next.octant_mask == 0xFF ? 0x00 : 0xFF;
            return SettingsChange{next, next.octant_mask ? "all octants shown" : "all octants hidden"};
        case Toggle::Planet:
            if (next.planet) {
                next = grid;
                next.planet = false;
                return SettingsChange{next, "planet off"};
            }
            next.planet = true;
            apply_planet_grid_defaults(next);
            return SettingsChange{next, "planet on"};
        case Toggle::SeaMode: {
            if (!scene.planet) return std::nullopt;
            // Switch mode keeping the sea of the settings where it is (not
            // the lower one of an ice age).
            const terrain::VoxelPlanet& sea = scene.glaciation ? *scene.glaciation->planet() : *scene.planet;
            if (next.config.voxels.sea.mode == terrain::SeaLevel::Mode::OceanFraction) {
                next.config.voxels.sea = terrain::SeaLevel::at_elevation(sea.sea_level_km());
                return SettingsChange{next, "sea level by elevation (km)"};
            }
            next.config.voxels.sea = terrain::SeaLevel::ocean_fraction(sea.ocean_fraction());
            return SettingsChange{next, "sea level by ocean fraction"};
        }
        case Toggle::Water:
            next.show_water = !next.show_water;
            return SettingsChange{next, next.show_water ? "water shown" : "water hidden"};
        case Toggle::Rivers:
            next.show_rivers = !next.show_rivers;
            return SettingsChange{next, next.show_rivers ? "rivers shown" : "rivers hidden"};
        case Toggle::IceSnow: {
            bool& from_rain = next.config.glacial.snowfall_from_precipitation;
            from_rain = !from_rain;
            return SettingsChange{next, from_rain ? "ice age snow from the rain model" : "ice age snow from the formula"};
        }
        case Toggle::StarRandom: {
            star::StarSystemParams& star = next.config.star_system;
            if (!star.random) {
                star.random = true;
                return SettingsChange{next, "orbit and spin drawn from the seed"};
            }
            // Keep the orbit and spin the seed gave, now as set values.
            star = star::resolve_star_system(star, next.config.tectonics.seed);
            star.max_eccentricity = settings.config.star_system.max_eccentricity;
            star.max_obliquity_deg = settings.config.star_system.max_obliquity_deg;
            star.random = false;
            return SettingsChange{next, "orbit and spin set by hand (kept as the seed drew them)"};
        }
        case Toggle::Moon: {
            bool& present = next.config.moon.present;
            present = !present;
            return SettingsChange{next, present ? "moon on" : "moon off"};
        }
        case Toggle::MoonRetrograde: {
            bool& back = next.config.moon.retrograde;
            back = !back;
            return SettingsChange{next, back ? "moon goes round retrograde" : "moon goes round prograde"};
        }
        case Toggle::MoonRandom: {
            star::MoonParams& moon = next.config.moon;
            if (!moon.random) {
                moon.random = true;
                return SettingsChange{next, "moon orbit angles drawn from the seed"};
            }
            // Keep the angles the seed gave, now as set values.
            moon = star::resolve_moon(moon, next.config.tectonics.seed);
            return SettingsChange{next, "moon orbit angles set by hand (kept as the seed drew them)"};
        }
        case Toggle::Edges:
        case Toggle::Faces:
        case Toggle::Poles:
        case Toggle::Clouds:
        case Toggle::Rain:
        case Toggle::StarLight:
        case Toggle::DailyMean:
        case Toggle::Constellations:
        case Toggle::SurfaceCamera:
        case Toggle::Gpu:
        case Toggle::Music: break;
    }
    return std::nullopt;
}

std::optional<std::string> toggle_display(DisplayOptions& display, Toggle id) {
    auto flip = [](bool& option, const char* on, const char* off) {
        option = !option;
        return std::string(option ? on : off);
    };
    switch (id) {
        case Toggle::Edges: return flip(display.edges, "", "");
        case Toggle::Faces: return flip(display.faces, "", "");
        case Toggle::Poles: return flip(display.poles, "", "");
        case Toggle::Clouds: return flip(display.clouds, "clouds shown", "clouds hidden");
        case Toggle::Rain: return flip(display.rain, "rain and snow shown", "rain and snow hidden");
        case Toggle::StarLight: return flip(display.star_light, "lit by the star", "lit from the camera");
        case Toggle::DailyMean:
            return flip(display.daily_mean, "starlight averaged over each day", "instantaneous starlight");
        case Toggle::Constellations:
            return flip(display.constellations, "constellations shown", "constellations hidden");
        case Toggle::Music: return flip(display.music, "music of the seasons on", "music off");
        case Toggle::RadialMode:
        case Toggle::Octant:
        case Toggle::AllOctants:
        case Toggle::Planet:
        case Toggle::SeaMode:
        case Toggle::Water:
        case Toggle::Rivers:
        case Toggle::IceSnow:
        case Toggle::StarRandom:
        case Toggle::Moon:
        case Toggle::MoonRetrograde:
        case Toggle::MoonRandom:
        case Toggle::SurfaceCamera:
        case Toggle::Gpu: break;
    }
    return std::nullopt;
}

SettingsChange step_color(const ViewSettings& settings, bool back) {
    const int count = settings.planet ? kColorModeCount : static_cast<int>(ColorMode::Terrain);
    const int step = back ? count - 1 : 1;
    return colored(settings, static_cast<ColorMode>((static_cast<int>(settings.color_mode) % count + step) % count));
}

SettingsChange switch_color(const ViewSettings& settings, ColorMode mode) {
    return colored(settings, settings.color_mode == mode ? ColorMode::BaseTriangle : mode);
}

SettingsChange step_cut(const ViewSettings& settings) {
    ViewSettings next = settings;
    next.cut = static_cast<HemisphereCut>((static_cast<int>(next.cut) + 1) % kHemisphereCutCount);
    return {next, std::string("cut: ") + to_string(next.cut)};
}

}  // namespace sphorex::viewer
