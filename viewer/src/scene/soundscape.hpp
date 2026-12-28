// Sphorex Viewer — what is heard where the eye is: how loud the wind, the
// rain, the rivers, the surf and the sea are there, and when a foot of who
// walks comes down and on what. sound_synth.hpp makes the sounds of it.
//
//  * WaterAround looks for the waters near the eye. Asking the terrain about
//    a place takes some tens of microseconds, so it asks about a few each
//    frame, drawn at random and more of them the nearer, and remembers the
//    nearest it found: their distance is taken again every frame, so that a
//    river grows louder evenly as one walks up to it.
//  * sound_mix() has the loudness of each from what is around.
//  * Footsteps counts the way walked, a foot for each stride.
#pragma once

#include "scene/deep_controls.hpp"
#include "scene/deep_world.hpp"
#include "scene/sound_synth.hpp"
#include "scene/theme.hpp"

#include <optional>
#include <vector>

namespace sphorex::viewer {

/// What there is at a place, for the ear.
enum class WaterKind : std::uint8_t { Land, Lake, River, Sea, Ice };

/// The nearest water of a kind (or the coast): how far, and the way to it.
struct HeardWater {
    double distance_m = 0.0;
    Vec3 towards;            ///< unit
    double speed_m_s = 0.0;  ///< a river's, how fast it runs
};

class WaterAround {
public:
    /// Nothing farther than this is heard (m).
    static constexpr double kReachM = 600.0;
    static constexpr int kPlacesAFrame = 4;

    /// Looks at some more places around the eye.
    void look(const DeepWorld& world, const Vec3& eye, int places = kPlacesAFrame);
    /// Forgets all: the ground is another, or the sea froze or thawed.
    void forget() { places_.clear(); }

    [[nodiscard]] std::optional<HeardWater> river(const Vec3& eye) const { return nearest(WaterKind::River, eye); }
    [[nodiscard]] std::optional<HeardWater> sea(const Vec3& eye) const { return nearest(WaterKind::Sea, eye); }
    /// Where the sea meets the land: from the land, the nearest sea; from
    /// the sea, the nearest land.
    [[nodiscard]] std::optional<HeardWater> coast(const Vec3& eye) const;

private:
    struct Place {
        WaterKind kind = WaterKind::Land;
        Vec3 at;
        double speed_m_s = 0.0;
    };
    [[nodiscard]] static Place place(const DeepWorld& world, const Vec3& dir);
    [[nodiscard]] std::optional<HeardWater> nearest(WaterKind kind, const Vec3& eye) const;
    void remember(const Place& place, const Vec3& eye);

    std::vector<Place> places_;
    Random random_{0x50D};
};

/// What is around the eye, for sound_mix().
struct Surroundings {
    double wind_m_s = 5.0;         ///< of the air over the ground
    double rain_mm_day = 0.0;      ///< falling there as water (snow makes no sound)
    double over_ground_m = 1.7;    ///< the eye; under 0 in a cave
    double over_sea_m = 0.0;       ///< the air thins with it
    bool roofed = false;           ///< something is over the eye: a tree, a rock
    bool under_water = false;
    Vec3 right;                    ///< the eye's (unit)
    std::optional<HeardWater> river, coast, sea;
};
[[nodiscard]] SoundMix sound_mix(const Surroundings& around);

class Footsteps {
public:
    /// Lets a frame of `dt` seconds pass, after the walker's step: the foot
    /// that came down in it, if one did, on what `theme` has the ground
    /// sound like.
    std::optional<Footfall> step(const DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker,
                                 const Theme& theme, double dt);
    /// The way from one foot to the next at a speed (m).
    [[nodiscard]] static double stride_m(double speed_m_s) { return 0.4 + 0.28 * speed_m_s; }

private:
    std::optional<Vec3> last_;  ///< the eye in the last frame, walking
    double walked_ = 0.0;       ///< since the last foot, in strides
    double next_ = 1.0;         ///< and when the next one comes down: no two strides are alike
    Random random_{0xF007};
    double falling_ = 0.0;      ///< how fast it fell in the last frame off the ground (m/s)
    double in_air_s_ = 0.0;
    bool left_ = false;
};

}  // namespace sphorex::viewer
