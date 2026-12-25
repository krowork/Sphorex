// What the viewer makes before its window shows a deep planet, and again
// when the panel's Apply asks for a new ground: the procedural planet, the
// deep planet's ground and world, its clouds, where the eye starts, and the
// boxes that tell how far the making has gone.
#pragma once

#include "deep_camera.hpp"
#include "deep_clouds.hpp"
#include "deep_world.hpp"
#include "options.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/progress.hpp>

#include <cstdint>
#include <memory>

namespace sphorex::viewer {

/// What a deep planet takes from the procedural planet, and its own
/// parameters leave as they are: its models, climate, star and clouds.
struct PlanetBase {
    procgen::PlanetConfig config;
    procgen::PlanetModels models;
    std::shared_ptr<const procgen::DeepClimate> climate;
    std::shared_ptr<const star::StarSystem> star;
    std::shared_ptr<const clouds::CloudField> clouds;
    std::uint64_t seed = 0;
};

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

/// The ground that a deep planet's own parameters make on it: its terrain,
/// with the detail and caves of deep.terrain.* and deep.caves.*, and (unless
/// deep.rivers_m3s is off) its rivers and lakes, of deep.rivers.* and
/// deep.waters.*.
struct DeepGround {
    terrain::DeepTerrainParams params;
    std::shared_ptr<const terrain::DeepWaters> waters;
    std::shared_ptr<const terrain::DeepValleys> valleys;
};

/// What make_ground() takes, in the unit of planet_models_cost(), if it carves
/// the valleys and lays out the waters (read from the cache, they take far less).
double ground_cost(const procgen::PlanetConfig& config, const DeepParams& deep);

/// Makes the ground, its valleys and waters from the cache if they are there, reporting into
/// `progress`.
DeepGround make_ground(const PlanetBase& base, const DeepParams& deep, ProgressSpan progress);

/// The world on that ground. Throws if deep.edits holds the edits of
/// another ground.
std::unique_ptr<DeepWorld> make_world(const PlanetBase& base, const DeepGround& ground, const DeepParams& deep);

/// The clouds over the world, unless they are hidden or the planet has none.
/// They hold the world's terrain: they go before it.
std::unique_ptr<DeepClouds> make_sky(const PlanetBase& base, const DeepWorld& world, const Options& options,
                                     const DeepParams& deep);

/// Whether the viewer makes pictures or timings, which stand still.
bool still_of(const Options& options);

/// All that the window shows, made before it opens on it (see load_planet()).
struct Loaded {
    PlanetBase base;
    DeepGround ground;
    std::unique_ptr<DeepWorld> world;
    DeepCamera camera;
};

/// Makes the planet, its ground and world, where the eye starts and the
/// first chunks it sees in a window of that shape, for the options; reports
/// into `progress` (and throws Cancelled if it is cancelled). It takes long,
/// and runs on a thread of its own while the window shows how far it has
/// gone.
Loaded load_planet(const Options& options, WindowShape window, ProgressSpan progress);

/// The ground made again by the panel's Apply, and the world on it.
struct NewGround {
    DeepGround ground;
    std::unique_ptr<DeepWorld> world;
};

/// The progress of a long computation in a box at the top of the window,
/// in the middle.
void draw_progress(const char* title, const Progress& progress);

/// While load_planet() works: the window, black, with how far it has gone
/// in the middle.
void draw_loading(const Progress& progress);

}  // namespace sphorex::viewer
