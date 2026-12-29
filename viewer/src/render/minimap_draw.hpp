// Sphorex Viewer — drawing the map of the ground around the eye (minimap.hpp).
#pragma once

#include "scene/minimap.hpp"

#include <raylib.h>

#include <cstdint>

namespace sphorex::viewer {

/// The map in the bottom right corner of the window: a disc with the way
/// looked at up, an arrow at its middle, the north on its rim and a scale
/// under it. Needs the window, as long as it lives.
class MinimapDrawing {
public:
    MinimapDrawing() = default;
    ~MinimapDrawing();
    MinimapDrawing(const MinimapDrawing&) = delete;
    MinimapDrawing& operator=(const MinimapDrawing&) = delete;

    /// Around `place` (a unit direction), looking along `ahead` (its part
    /// along the ground), on a planet whose sea is `planet_radius_m` from its
    /// centre.
    void draw(const Minimap& map, const Vec3& place, const Vec3& ahead, double planet_radius_m);
    /// Whether a point of the window is on it.
    [[nodiscard]] static bool covers(Vector2 point);

private:
    Texture2D texture_{};
    std::uint64_t drawn_ = 0;  ///< Minimap::made() of the picture in it
};

}  // namespace sphorex::viewer
