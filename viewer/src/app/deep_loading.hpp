// What the viewer makes before its window shows a deep planet, and again
// when the panel's Apply asks for a new ground: the deep planet
// (which the library builds), its world, its clouds, where the eye starts, and the
// boxes that tell how far the making has gone.
#pragma once

#include "scene/deep_camera.hpp"
#include "scene/deep_clouds.hpp"
#include "scene/deep_world.hpp"
#include "scene/options.hpp"
#include "scene/seasons.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/progress.hpp>

#include <memory>

namespace sphorex::viewer {

/// What a DeepWorld takes to make, and the eye to find where it starts.
inline constexpr double kWorldCost = 300.0;
/// What the first chunks a DeepWorld picks take, the first time it looks
/// at the ground's ranges.
inline constexpr double kFirstPicksCost = 7'500.0;

/// The window the first chunks are picked for: its width over its height,
/// and its height in pixels.
struct WindowShape {
    double aspect = 1.0;
    double pixels_high = 1.0;
};

/// The window's, as it is now.
WindowShape window_shape();

/// The deep planet of these parameters, its valleys and rivers from the cache
/// of deep.cache if they are there; on the models of `previous` (null: none)
/// if they are the same, and with the parts of extension(). Tells how long it took.
procgen::DeepPlanet make_planet(const procgen::PlanetConfig& config, const DeepParams& deep,
                                const procgen::DeepPlanet* previous, ProgressSpan progress);

/// The world on its ground. Throws if deep.edits holds the edits of
/// another ground.
std::unique_ptr<DeepWorld> make_world(const procgen::DeepPlanet& planet, const DeepParams& deep);

/// The clouds over the world, unless they are hidden or the planet has none.
/// They hold the world's terrain: they go before it.
std::unique_ptr<DeepClouds> make_sky(const procgen::DeepPlanet& planet, const DeepWorld& world, const Options& options,
                                     const DeepParams& deep);

/// Whether the viewer makes pictures or timings, which stand still.
bool still_of(const Options& options);

/// The step of the year (0 on) the sea's ice is in: it changes at each, and
/// its chunks are made again.
long ice_step(const SeasonMap& seasons, double t_days);
/// Gives the sea of a planet its ice in a step, half way through it; none
/// under 0. Its world has then to renew_ice() what it made before.
void freeze_sea(const procgen::DeepPlanet& planet, std::shared_ptr<const SeasonMap> seasons, long step);

/// All that the window shows, made before it opens on it (see load_planet()).
struct Loaded {
    procgen::DeepPlanet planet;
    std::unique_ptr<DeepWorld> world;
    DeepCamera camera;
    double t_days = 0.0;  ///< the time it starts at
    /// If the sea has its ice (null: made when it is needed): it is there
    /// from the first chunks on, which else would be made twice.
    std::shared_ptr<const SeasonMap> seasons;
    long ice_step = -1;
};

/// Makes the planet, its ground and world, where the eye starts and the
/// first chunks it sees in a window of that shape, for the options; reports
/// into `progress` (and throws Cancelled if it is cancelled). It takes long,
/// and runs on a thread of its own while the window shows how far it has
/// gone.
Loaded load_planet(const Options& options, WindowShape window, ProgressSpan progress);

/// The progress of a long computation in a box at the top of the window,
/// in the middle.
void draw_progress(const char* title, const Progress& progress);

/// While load_planet() works: the window, black, with how far it has gone
/// in the middle.
void draw_loading(const Progress& progress);

}  // namespace sphorex::viewer
