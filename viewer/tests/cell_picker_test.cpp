// Tests of the cells hovered and selected (no window or GPU required).
#include "cell_picker.hpp"
#include "planet_scene_fixtures.hpp"
#include "test_framework.hpp"

#include <optional>

using namespace sphorex;
using namespace sphorex::viewer;
using sphorex::viewer::test::base_scene;

namespace {

/// The cell seen straight down from over this direction.
std::optional<PickResult> pick_over(const Scene& scene, const Vec3& towards) {
    const Vec3 up = towards.normalized();
    return pick(scene, up * 3.0, up * -1.0);
}

Camera3D camera_at(float x) {
    Camera3D cam{};
    cam.position = {x, 0.0f, 3.0f};
    cam.target = {0.0f, 0.0f, 0.0f};
    cam.up = {0.0f, 0.0f, 1.0f};
    cam.fovy = 45.0f;
    return cam;
}

}  // namespace

TEST_CASE(cell_picker_selects_and_describes) {
    const Scene& scene = base_scene();
    CellPicker picker;
    CHECK(!picker.shown());
    const std::optional<PickResult> hit = pick_over(scene, {0.3, -0.5, 0.7});
    CHECK(hit.has_value());
    picker.select(scene, hit);
    CHECK(picker.selected() == hit->cell_index);
    CHECK(picker.selected_id(scene) == scene.geometry.cells[hit->cell_index].cell.id);
    const std::optional<CellPicker::Shown> shown = picker.shown();
    CHECK(shown && shown->index == hit->cell_index && shown->selected && shown->verified);
    picker.select(scene, std::nullopt);  // a click on nothing
    CHECK(!picker.selected());
    picker.select(scene, hit);
    picker.deselect();
    CHECK(!picker.selected_id(scene));
}

TEST_CASE(cell_picker_shows_the_hovered_cell_first) {
    const Scene& scene = base_scene();
    CellPicker picker;
    const std::optional<PickResult> selected = pick_over(scene, {0.3, -0.5, 0.7});
    const std::optional<PickResult> hovered = pick_over(scene, {-0.6, 0.2, -0.4});
    CHECK(selected && hovered && selected->cell_index != hovered->cell_index);
    picker.select(scene, selected);
    picker.hover(scene, {10.0f, 10.0f}, camera_at(1.0f), false, [&] { return hovered; });
    CHECK(picker.hovered() == hovered->cell_index);
    const std::optional<CellPicker::Shown> shown = picker.shown();
    CHECK(shown && shown->index == hovered->cell_index && !shown->selected);
}

TEST_CASE(cell_picker_picks_again_only_when_something_moved) {
    const Scene& scene = base_scene();
    const std::optional<PickResult> hit = pick_over(scene, {0.3, -0.5, 0.7});
    CellPicker picker;
    int picks = 0;
    auto pick_once = [&] {
        ++picks;
        return hit;
    };
    picker.hover(scene, {10.0f, 10.0f}, camera_at(1.0f), false, pick_once);
    CHECK(picks == 1);
    picker.hover(scene, {10.0f, 10.0f}, camera_at(1.0f), false, pick_once);
    CHECK(picks == 1);  // nothing moved
    picker.hover(scene, {11.0f, 10.0f}, camera_at(1.0f), false, pick_once);
    CHECK(picks == 2);  // the mouse
    picker.hover(scene, {11.0f, 10.0f}, camera_at(2.0f), false, pick_once);
    CHECK(picks == 3);  // the camera
    picker.hover(scene, {12.0f, 10.0f}, camera_at(2.0f), true, pick_once);
    CHECK(picks == 3);  // rotating
    picker.repick();
    picker.hover(scene, {12.0f, 10.0f}, camera_at(2.0f), false, pick_once);
    CHECK(picks == 4);
    picker.hover(scene, {12.0f, 10.0f}, camera_at(2.0f), false, [] { return std::optional<PickResult>{}; });
    CHECK(picks == 4);
    CHECK(picker.hovered() == hit->cell_index);
}

TEST_CASE(cell_picker_keeps_the_selection_in_a_new_scene) {
    const Scene& scene = base_scene();
    const std::optional<PickResult> hit = pick_over(scene, {0.3, -0.5, 0.7});
    CellPicker picker;
    picker.select(scene, hit);
    picker.hover(scene, {10.0f, 10.0f}, camera_at(1.0f), false, [&] { return hit; });
    const std::optional<CellId> id = picker.selected_id(scene);
    picker.adopt(scene, id);
    CHECK(!picker.hovered());
    CHECK(picker.selected_id(scene) == id);
    picker.adopt(scene, std::nullopt);
    CHECK(!picker.selected());
    // A new scene picks again, even if nothing moved.
    int picks = 0;
    picker.hover(scene, {10.0f, 10.0f}, camera_at(1.0f), false, [&] {
        ++picks;
        return hit;
    });
    CHECK(picks == 1);
}
