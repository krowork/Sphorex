// Tests of what the renderer works out from a scene before it reaches the GPU
// (SceneRenderer::prepare): no window or GPU required.
#include "planet_scene_fixtures.hpp"
#include "renderer.hpp"
#include "scene.hpp"
#include "test_framework.hpp"

using namespace sphorex;
using namespace sphorex::viewer;

TEST_CASE(prepare_plain_grid_without_clouds) {
    // The plain grid has no planet, so no mesh of the clouds' columns.
    ViewSettings s;
    s.depth = 3;
    s.num_shells = 4;
    const Scene scene = build_scene(s);
    CHECK(!scene.cloud_layer.mesh);
    const SceneRenderer::Prepared prepared = SceneRenderer::prepare(scene);
    CHECK(prepared.vertices.size() == 3 * scene.geometry.triangle_count());
    CHECK(!prepared.face_blocks.empty());
    CHECK(prepared.level_cell_angles.empty());
    CHECK(prepared.corner_texels.empty());
    CHECK(prepared.cones.empty());
}

TEST_CASE(prepare_planet_with_clouds) {
    const Scene& scene = test::base_scene();
    CHECK(scene.cloud_layer.mesh != nullptr);
    const SceneRenderer::Prepared prepared = SceneRenderer::prepare(scene);
    CHECK(prepared.vertices.size() == 3 * scene.geometry.triangle_count());
    CHECK(!prepared.level_cell_angles.empty());
    CHECK(!prepared.corner_texels.empty());
    CHECK(!prepared.cones.empty());
}
