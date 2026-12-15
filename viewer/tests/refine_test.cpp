// Tests of the cells finer than the planet's (no window or GPU required).
#include "planet_scene_fixtures.hpp"
#include "refine.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

/// The radius of each vertex of the faces [first, end).
std::vector<double> radii(const RefinedFaces& faces, std::size_t first, std::size_t end) {
    std::vector<double> out;
    for (std::size_t v = first; v < end; ++v) {
        const float* p = &faces.positions[3 * v];
        out.push_back(std::sqrt(double{p[0]} * p[0] + double{p[1]} * p[1] + double{p[2]} * p[2]));
    }
    return out;
}

}  // namespace

TEST_CASE(refine_source_takes_the_tops_of_the_columns) {
    const Scene& scene = test::base_scene();
    const auto source = RefineSource::of(scene, 0.5);
    CHECK(source != nullptr);
    if (!source) return;
    const auto& columns = scene.models.planet->columns();
    CHECK(source->ground.size() == columns.size());
    bool grounded = true, coasts = true;
    std::size_t near_only = 0;
    for (std::size_t c = 0; c < columns.size(); ++c) {
        grounded = grounded && source->ground[c] >= columns[c].rock_shells &&
                   source->ground_color[c] != RefineSource::kNoColor;
        if (source->water[c] == 0 && source->near_water[c] > 0) {
            ++near_only;
            bool any = false;
            for (const std::uint32_t n : columns[c].neighbors) any = any || source->water[n] == source->near_water[c];
            coasts = coasts && any;
        }
    }
    CHECK(grounded);
    CHECK(coasts && near_only > 0);
    // Not when the planet is not drawn whole.
    ViewSettings cut = scene.settings;
    cut.shrink = 0.8;
    CHECK(RefineSource::of(build_scene(cut), 0.5) == nullptr);
}

TEST_CASE(refined_patches_stand_on_the_relief) {
    const Scene& scene = test::base_scene();
    const auto source = RefineSource::of(scene, 0.5);
    if (!source) return;
    const RadialLayers& layers = scene.models.planet->grid().layers();
    std::set<double> boundaries;
    for (std::uint32_t k = 0; k <= layers.num_shells(); ++k) boundaries.insert(layers.boundary(k));
    auto on_boundary = [&](double r) {
        const auto at = boundaries.lower_bound(r - 1e-6);
        return (at != boundaries.end() && std::abs(*at - r) < 1e-6) || std::abs(r - 0.5) < 1e-6;
    };
    std::size_t with_water = 0;
    for (std::size_t patch = 0; patch < kDetailPatches; patch += 97) {
        for (const int extra : {1, 3}) {
            const RefinedFaces faces = refine_patch(*source, patch, extra);
            CHECK(faces.vertices() % 3 == 0 && faces.first_water % 3 == 0);
            CHECK(faces.positions.size() == 3 * faces.vertices() && faces.water_shells.size() == faces.vertices());
            // Every cell has its cap: one triangle, then walls of two.
            CHECK(faces.first_water / 3 >= (std::size_t{1} << extra));
            const std::vector<double> r = radii(faces, 0, faces.vertices());
            CHECK(std::all_of(r.begin(), r.end(), on_boundary));
            // The edges of the patch reach down to the bottom.
            CHECK(std::abs(*std::min_element(r.begin(), r.begin() + static_cast<long>(faces.first_water)) - 0.5) < 1e-6);
            // The column's colours, and of the water its own or a neighbour's.
            const std::size_t column = patch;  // a column is a patch at depth 5
            for (std::size_t v = 0; v < faces.first_water; ++v) CHECK(faces.colors[v] == source->ground_color[column]);
            for (std::size_t v = faces.first_water; v < faces.vertices(); ++v) {
                CHECK(faces.colors[v] == source->water_color[column] || faces.colors[v] == source->near_water_color[column]);
                CHECK(faces.water_shells[v] >= 1.0f);
            }
            if (faces.vertices() > faces.first_water) ++with_water;
        }
    }
    CHECK(with_water > 0);
}

TEST_CASE(refined_faces_face_out) {
    const Scene& scene = test::base_scene();
    const auto source = RefineSource::of(scene, 0.5);
    if (!source) return;
    // Every face, cap or wall, is wound counter-clockwise seen from where its
    // normal points, and a wall's normal points out of the cell whose it is:
    // away from the patch at its edges.
    const std::size_t patch = 300;
    const RefinedFaces faces = refine_patch(*source, patch, 3);
    const Vec3 middle = surface_triangle(surface_cell_id(patch, kDetailPatchDepth)).vertex_centroid();
    bool wound = true, out = true;
    for (std::size_t t = 0; t < faces.vertices(); t += 3) {
        Vec3 p[3];
        for (std::size_t k = 0; k < 3; ++k) {
            const float* x = &faces.positions[3 * (t + k)];
            p[k] = {x[0], x[1], x[2]};
        }
        const float* nx = &faces.normals[3 * t];
        const Vec3 n{nx[0], nx[1], nx[2]};
        wound = wound && dot(cross(p[1] - p[0], p[2] - p[0]), n) > 0.0;
        const Vec3 centre = (p[0] + p[1] + p[2]) / 3.0;
        const bool wall = std::abs(dot(n, centre.normalized())) < 0.5;
        // At the patch's edges (reaching its bottom) away from its middle.
        if (wall && std::min({p[0].length(), p[1].length(), p[2].length()}) < 0.5 + 1e-6) {
            out = out && dot(n, centre.normalized() - middle.normalized()) > 0.0;
        }
    }
    CHECK(wound);
    CHECK(out);
}

TEST_CASE(refined_cells_under_the_sea_fill_up_to_it) {
    const Scene& scene = test::base_scene();
    const auto source = RefineSource::of(scene, 0.5);
    if (!source) return;
    const RadialLayers& layers = scene.models.planet->grid().layers();
    // An ocean column: the caps of its water stand at its water's top.
    std::size_t column = 0;
    while (column < source->water.size() && source->water[column] == 0) ++column;
    CHECK(column < source->water.size());
    if (column == source->water.size()) return;
    const RefinedFaces faces = refine_patch(*source, column, 2);
    const double top = layers.boundary(source->water[column]);
    const std::vector<double> r = radii(faces, faces.first_water, faces.vertices());
    CHECK(!r.empty());
    CHECK(std::all_of(r.begin(), r.end(), [&](double x) { return x <= top + 1e-6; }));
    CHECK(std::any_of(r.begin(), r.end(), [&](double x) { return std::abs(x - top) < 1e-6; }));
}
