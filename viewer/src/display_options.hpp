// Sphorex Viewer — what of the scene is drawn and how it is lit. Changing it
// rebuilds nothing. Free of any windowing dependency, like scene.hpp.
#pragma once

#include "atmosphere.hpp"

namespace sphorex::viewer {

struct DisplayOptions {
    bool edges = false;
    bool faces = true;
    bool poles = true;  ///< the spin axis out of the north and south poles
    bool clouds = true;       ///< clouds in the planet's air cells
    bool rain = true;         ///< rain and snow in the air cells under them
    bool star_light = true;   ///< planet lit by its star (else by the headlight)
    bool daily_mean = false;  ///< starlight averaged over each day
    bool constellations = false;  ///< figures and names of the best-known constellations over the far stars
    bool music = false;       ///< music of the season (assets/music), if there is any; off at start
    AirLook air;              ///< seen from the surface camera
    /// Density of the clouds seen from it, over that from orbit: there the
    /// ground has to show through them.
    double surface_cloud_density = 6.0;
};

}  // namespace sphorex::viewer
