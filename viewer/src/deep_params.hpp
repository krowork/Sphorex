// Sphorex Viewer — the parameters of a deep planet (deep_app.hpp)
// that are not the planet's own: how it is seen and stored, its terrain's
// detail and caves, its rivers and lakes, its ball, its clouds and their
// heaps, and its water and air as they are drawn. Set by the --deep-*
// options and by name as `deep.*` in a parameter file (parameter_file.hpp).
// Free of any windowing dependency.
#pragma once

#include "deep_heaps.hpp"

#include <sphorex/procgen/deep_rivers.hpp>
#include <sphorex/terrain/deep_terrain.hpp>
#include <sphorex/terrain/deep_valleys.hpp>
#include <sphorex/terrain/deep_waters.hpp>

#include <string>

namespace sphorex::viewer {

/// How a deep planet's water and air are drawn (deep_renderer.hpp).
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
    /// (material_textures.hpp) over their colours. A prototype: off.
    bool textures = false;
};

struct DeepParams {
    // How it is seen and stored (also --deep-pixels, --deep-height,
    // --deep-rivers, --deep-cache and --deep-edits).
    double pixels = 6.0;  ///< its cells look at most this large
    double height_m = 1.7;  ///< of the eye over the ground at the start
    /// The least discharge of its rivers (m³/s); none if < 0 (off).
    double rivers_m3s = 100.0;
    /// Where the rivers, once laid out, are kept for the next time: empty for
    /// the user's cache folder ($XDG_CACHE_HOME/sphorex or ~/.cache/sphorex),
    /// "off" for nowhere.
    std::string cache;
    std::string edits;  ///< where its edits are kept (empty: not kept)
    /// Frames drawn a second at most, so that the GPU is not kept working
    /// (and warming) for more than are needed; 0 for as many as the screen
    /// shows. Not for --benchmark, --deep-turns and --deep-fly,
    /// which take all they can (--deep-fly up to its own).
    double max_fps = 60.0;

    // The ball (DeepWorldOptions) and its clouds (DeepCloudsOptions).
    int depth = 45;            ///< of the ball: cells of 0.9 m on the Earth
    double sky_m = 20'000.0;   ///< of air over the sea level
    double cloud_pixels = 20.0;  ///< the clouds' cells look at most this large
    HeapParams heaps;            ///< the numbers of its heaps (cumulus and cumulonimbus)

    // The terrain: those of DeepTerrainParams that do not come from the
    // planet (its plates, its sea and the range of its relief do).
    double tectonic_spacing_km = 15.0;
    double detail_wavelength_m = 50'000.0;
    double detail_amplitude_m = 400.0;
    double detail_gain = 0.6;
    terrain::DeepMountainParams mountains;
    terrain::DeepRegionParams regions;
    terrain::DeepCaveParams caves;

    /// The valleys that water cuts in it, and their gullies: with them or not.
    bool carved = true;
    terrain::DeepValleyParams valleys;

    /// Trees, stones... over the ground (procgen::GroundCover), this many
    /// times as often as its biomes have them; 0: none.
    double cover = 1.0;

    // The rivers and lakes: those of DeepRiverParams but the least discharge
    // (rivers_m3s), and the shapes of their banks, valleys and meanders.
    double river_width_coefficient = 4.0;
    double river_depth_coefficient = 0.3;
    double river_cell_km = 4.5;
    double river_step_m = 500.0;
    bool lakes = true;
    terrain::DeepWaterParams waters;

    DeepView view;  ///< its water and air as they are drawn

    /// Puts its terrain's into those of a planet's terrain.
    void apply_to(terrain::DeepTerrainParams& params) const {
        params.tectonic_spacing_km = tectonic_spacing_km;
        params.detail_wavelength_m = detail_wavelength_m;
        params.detail_amplitude_m = detail_amplitude_m;
        params.detail_gain = detail_gain;
        params.mountains = mountains;
        params.regions = regions;
        params.caves = caves;
    }

    /// Do both make the same ground: the same ball, terrain, rivers and lakes?
    [[nodiscard]] bool same_ground(const DeepParams& other) const {
        terrain::DeepTerrainParams mine, theirs;
        apply_to(mine);
        other.apply_to(theirs);
        return mine == theirs && carved == other.carved && (!carved || valleys == other.valleys) &&
               river_params() == other.river_params() && depth == other.depth &&
               sky_m == other.sky_m && cover == other.cover;
    }

    /// Those of its rivers and lakes (of rivers_m3s ≥ 0: none if not).
    [[nodiscard]] procgen::DeepRiverParams river_params() const {
        procgen::DeepRiverParams params;
        params.min_discharge_m3s = rivers_m3s;
        params.width_coefficient = river_width_coefficient;
        params.depth_coefficient = river_depth_coefficient;
        params.cell_km = river_cell_km;
        params.step_m = river_step_m;
        params.lakes = lakes;
        params.shapes = waters;
        return params;
    }
};

}  // namespace sphorex::viewer
