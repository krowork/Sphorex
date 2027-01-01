// Sphorex Viewer — whether something stands over the eye: it keeps off it what
// falls, and dulls the sound of the rain.
#pragma once

#include "scene/deep_world.hpp"

#include <optional>

namespace sphorex::viewer {

/// Whether something stands over the eye within kReachM. A ray that long
/// through the cells takes about half a millisecond: it is cast again only once
/// the eye is in another cell, or the cells changed (forget()).
class RoofOver {
public:
    /// Nothing falls on the eye with something this near over it (m).
    static constexpr double kReachM = 40.0;

    [[nodiscard]] bool over(const DeepWorld& world, const Vec3& eye) {
        const std::optional<DeepCellId> cell = world.ball().locate(eye);
        if (!known_ || cell != cell_) {
            roofed_ = world.cast(eye, eye.normalized(), kReachM).has_value();
            cell_ = cell;
            known_ = true;
        }
        return roofed_;
    }
    void forget() noexcept { known_ = false; }

private:
    bool known_ = false;
    std::optional<DeepCellId> cell_;
    bool roofed_ = false;
};

}  // namespace sphorex::viewer
