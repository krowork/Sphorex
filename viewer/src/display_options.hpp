// Sphorex Viewer — what of the scene is drawn and how it is lit. Changing it
// rebuilds nothing. Free of any windowing dependency, like scene.hpp.
#pragma once

namespace sphorex::viewer {

struct DisplayOptions {
    bool edges = true;
    bool faces = true;
    bool axes = true;
    bool clouds = true;       ///< clouds in the planet's air cells
    bool rain = true;         ///< rain and snow in the air cells under them
    bool star_light = true;   ///< planet lit by its star (else by the headlight)
    bool daily_mean = false;  ///< starlight averaged over each day
};

}  // namespace sphorex::viewer
