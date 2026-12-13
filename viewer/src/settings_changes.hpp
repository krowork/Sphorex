// Sphorex Viewer — what each switch and key does to the settings. Free of any
// windowing dependency, like scene.hpp.
#pragma once

#include "display_options.hpp"
#include "scene.hpp"

#include <optional>
#include <string>

namespace sphorex::viewer {

/// What a switch turns on or off: the settings, the display options or, the
/// last ones, the camera and the GPU, which are the app's.
enum class Toggle { RadialMode, Edges, Faces, Poles, Octant, AllOctants, Planet, SeaMode, Water, Clouds, Rain, Rivers, IceSnow, StarRandom, Moon, MoonRetrograde, MoonRandom, StarLight, DailyMean, Constellations, SurfaceCamera, Music, Gpu };

/// New settings, for the scene to be rebuilt with, and what to tell the user.
struct SettingsChange {
    ViewSettings settings;
    std::string message;
};

/// Flips a switch of the settings; nothing if it is not one of them
/// or cannot be flipped. `scene` is the one built from `settings`,
/// `arg` the octant of Toggle::Octant and `grid` the settings that
/// switching the planet off goes back to.
[[nodiscard]] std::optional<SettingsChange> toggle_setting(const ViewSettings& settings, const Scene& scene,
                                                           const ViewSettings& grid, Toggle id, int arg = 0);

/// Flips a switch of the display options and returns what to tell the user
/// (empty: it needs no words); nothing if it is not one of them.
std::optional<std::string> toggle_display(DisplayOptions& display, Toggle id);

/// The next colour mode, or the previous one; the planet's modes are only
/// offered while it is shown.
[[nodiscard]] SettingsChange step_color(const ViewSettings& settings, bool back);
/// Colours by `mode`, or by base triangle if it already does.
[[nodiscard]] SettingsChange switch_color(const ViewSettings& settings, ColorMode mode);
/// The next hemisphere cut.
[[nodiscard]] SettingsChange step_cut(const ViewSettings& settings);

}  // namespace sphorex::viewer
