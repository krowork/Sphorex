#include "cell_picker.hpp"

#include <raymath.h>

namespace sphorex::viewer {

std::optional<CellId> CellPicker::selected_id(const Scene& scene) const {
    if (!selected_) return std::nullopt;
    return scene.geometry.cells[*selected_].cell.id;
}

std::optional<CellPicker::Shown> CellPicker::shown() const {
    const std::optional<std::size_t> index = hovered_ ? hovered_ : selected_;
    if (!index) return std::nullopt;
    const bool is_selected = index == selected_;
    return Shown{*index, is_selected, is_selected ? selected_verified_ : hover_verified_};
}

void CellPicker::select(const Scene& scene, const std::optional<PickResult>& hit) {
    if (hit) {
        selected_ = hit->cell_index;
        selected_verified_ = verify_pick(scene, *hit);
    } else {
        selected_.reset();
    }
}

void CellPicker::adopt(const Scene& scene, std::optional<CellId> keep) {
    hovered_.reset();
    selected_.reset();
    if (keep) {
        for (std::size_t i = 0; i < scene.geometry.cells.size(); ++i) {
            if (scene.geometry.cells[i].cell.id == *keep) selected_ = i;
        }
    }
    force_ = true;
}

void CellPicker::hover(const Scene& scene, Vector2 mouse, const Camera3D& camera, bool rotating, const Pick& pick) {
    const bool moved = !Vector2Equals(mouse, last_mouse_) || !Vector3Equals(camera.position, last_camera_.position) ||
                       !Vector3Equals(camera.target, last_camera_.target);
    if (!moved && !force_) return;
    last_mouse_ = mouse;
    last_camera_ = camera;
    force_ = false;
    if (rotating) return;
    if (const std::optional<PickResult> hit = pick()) {
        hovered_ = hit->cell_index;
        hover_verified_ = verify_pick(scene, *hit);
    } else {
        hovered_.reset();
    }
}

}  // namespace sphorex::viewer
