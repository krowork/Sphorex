// Sphorex Viewer — the parameters of a deep planet (deep_app.hpp)
// that are not the planet's own: those of its ground, which are the
// library's (procgen::DeepPlanetConfig), and the viewer's: how it is seen and
// stored, its clouds and their heaps, and its water and air as they are
// drawn. Set by the --deep-* options and by name as `deep.*` in a parameter
// file (parameter_file.hpp).
// Free of any windowing dependency.
#pragma once

#include "scene/deep_heaps.hpp"

#include <sphorex/procgen/deep_planet.hpp>

#include <string>

namespace sphorex::viewer {

/// How a deep planet is drawn: its water, its air, its theme (deep_renderer.hpp).
struct DeepView {
    /// The water takes this much of the light per metre through it (1/m):
    /// with 0.06 the bottom is gone some 50 m down.
    double water_sigma = 0.06;
    /// As much, of rivers and lakes: they carry silt, and look dark a few
    /// metres deep.
    double fresh_sigma = 0.35;
    /// The air's haze at the sea's level: what is this far (m) along the sea
    /// is seen through e times less of its light.
    double air_m = 30'000.0;
    /// The haze is e times thinner this much higher (m).
    double air_scale_m = 3'000.0;
    /// The sky's blue thins out with height over this scale (m).
    double sky_scale_m = 25'000.0;
    /// On the surface, what is far is blurred: by at most this much (the
    /// deviation of a gaussian, in the window's pixels; 0: not at all), and
    /// by 1 − 1/e of it at this distance (m), less through the binoculars.
    double blur_px = 3.0;
    double blur_m = 10'000.0;
    /// The ground near the eye shows the textures of its materials
    /// (material_textures.hpp) over their colours.
    bool textures = true;
    /// The snow of the season lies on the ground and the trees (seasons.hpp).
    bool snow = true;
    /// The sea has its ice (terrain/sea_ice.hpp).
    bool sea_ice = true;
    /// What falls (falling_cells.hpp) goes from cell to cell, fading out of
    /// some and into others; else it moves smoothly. Finer than kFineM, the
    /// cells are hardly seen, and there are many: that has its own switch.
    bool fall_fades = true;
    bool fall_fades_fine = false;
    static constexpr double kFineM = 0.25;
    /// The switch for cells so thick (m).
    [[nodiscard]] bool& fades_in(double cell_m) noexcept { return cell_m < kFineM ? fall_fades_fine : fall_fades; }
    [[nodiscard]] bool fades_in(double cell_m) const noexcept { return cell_m < kFineM ? fall_fades_fine : fall_fades; }
    /// What it all looks like (theme.hpp): the name of a theme, or the path of
    /// its folder (--theme).
    std::string theme = "four_seasons";
};

struct DeepParams {
    /// What it is made of: its ball, its terrain, its rivers and what stands
    /// on it.
    procgen::DeepPlanetConfig ground;

    // How it is seen and stored (also --deep-pixels, --deep-height,
    // --deep-cache and --deep-edits).
    double pixels = 6.0;  ///< its cells look at most this large
    double far_coarser = 2.0;  ///< but the far ones, this many times larger (DeepWorldOptions)
    double height_m = 1.7;  ///< of the eye over the ground at the start
    /// Where the valleys and the rivers, once made, are kept for the next
    /// time: empty for the user's cache folder ($XDG_CACHE_HOME/sphorex or
    /// ~/.cache/sphorex), "off" for nowhere. Of more than 2 GB there, those
    /// unused for the longest are removed.
    std::string cache;
    std::string edits;  ///< where its edits are kept (empty: not kept)
    /// Frames drawn a second at most, so that the GPU is not kept working
    /// (and warming) for more than are needed; 0 for as many as the screen
    /// shows. Not for --benchmark, --deep-turns and --deep-fly,
    /// which take all they can (--deep-fly up to its own).
    double max_fps = 60.0;

    // Its clouds (DeepCloudsOptions).
    double cloud_pixels = 20.0;  ///< the clouds' cells look at most this large
    HeapParams heaps;            ///< the numbers of its heaps (cumulus and cumulonimbus)

    DeepView view;  ///< its water and air as they are drawn
};

}  // namespace sphorex::viewer
