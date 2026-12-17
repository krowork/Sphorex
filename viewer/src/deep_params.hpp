// Sphorex Viewer — the parameters of a deep planet (--deep, deep_app.hpp)
// that are not the planet's own: how it is seen and stored, its terrain's
// detail and caves, its ball and its clouds. Set by the --deep-* options and
// by name as `deep.*` in a parameter file (parameter_file.hpp). Free of any
// windowing dependency.
#pragma once

#include <sphorex/terrain/deep_terrain.hpp>

#include <string>

namespace sphorex::viewer {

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

    // The ball (DeepWorldOptions) and its clouds (DeepCloudsOptions).
    int depth = 45;            ///< of the ball: cells of 0.9 m on the Earth
    double sky_m = 20'000.0;   ///< of air over the sea level
    double cloud_pixels = 20.0;  ///< the clouds' cells look at most this large

    // The terrain: those of DeepTerrainParams that do not come from the
    // planet (its plates, its sea and the range of its relief do).
    double tectonic_spacing_km = 15.0;
    double detail_wavelength_m = 50'000.0;
    double detail_amplitude_m = 400.0;
    double detail_gain = 0.6;
    terrain::DeepCaveParams caves;

    /// Puts its terrain's into those of a planet's terrain.
    void apply_to(terrain::DeepTerrainParams& params) const {
        params.tectonic_spacing_km = tectonic_spacing_km;
        params.detail_wavelength_m = detail_wavelength_m;
        params.detail_amplitude_m = detail_amplitude_m;
        params.detail_gain = detail_gain;
        params.caves = caves;
    }
};

}  // namespace sphorex::viewer
