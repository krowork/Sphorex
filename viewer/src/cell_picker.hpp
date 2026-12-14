// Sphorex Viewer — the cells under the mouse and clicked on: which they are,
// and whether the core agrees with each pick (verify_pick()). It needs
// raylib's types but no window, so it can be tested.
#pragma once

#include "scene.hpp"
#include "scene_pick.hpp"

#include <raylib.h>

#include <cstddef>
#include <functional>
#include <optional>

namespace sphorex::viewer {

class CellPicker {
public:
    /// Indices into SceneGeometry::cells.
    [[nodiscard]] std::optional<std::size_t> hovered() const { return hovered_; }
    [[nodiscard]] std::optional<std::size_t> selected() const { return selected_; }
    /// The selected cell, as the scene's grid names it.
    [[nodiscard]] std::optional<CellId> selected_id(const Scene& scene) const;

    /// The cell to describe: the hovered one, else the selected one.
    struct Shown {
        std::size_t index = 0;
        bool selected = false;  ///< it is the selected cell
        bool verified = false;  ///< the core agrees with its pick
    };
    [[nodiscard]] std::optional<Shown> shown() const;

    /// Selects the cell that was hit, or none.
    void select(const Scene& scene, const std::optional<PickResult>& hit);
    void deselect() { selected_.reset(); }
    /// The scene was replaced: nothing is hovered, and the cell `keep` is
    /// selected if the new scene shows it.
    void adopt(const Scene& scene, std::optional<CellId> keep);

    /// The next hover() picks again, even if nothing has moved.
    void repick() { force_ = true; }
    /// Picks the hovered cell with `pick`, if the mouse or the camera has
    /// moved since the last time (or repick() was called) and the view is not
    /// `rotating` (picking would only slow it down).
    using Pick = std::function<std::optional<PickResult>()>;
    void hover(const Scene& scene, Vector2 mouse, const Camera3D& camera, bool rotating, const Pick& pick);

private:
    std::optional<std::size_t> hovered_;
    std::optional<std::size_t> selected_;
    bool hover_verified_ = false;
    bool selected_verified_ = false;
    bool force_ = true;
    Vector2 last_mouse_{-1, -1};
    Camera3D last_camera_{};
};

}  // namespace sphorex::viewer
