// Tests of where the surface camera stands and how it walks (no window or GPU required).
#include "scene_pick.hpp"
#include "surface.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

ViewSettings planet_settings(int depth) {
    ViewSettings s;
    s.planet = true;
    apply_planet_grid_defaults(s);
    s.depth = depth;
    s.config.climate.grid_depth = 2;
    s.config.voxels.sea = terrain::SeaLevel::ocean_fraction(0.6);
    return s;
}

/// A scene with rivers.
const Scene& planet() {
    static const Scene scene = build_scene(planet_settings(kRiverMinDepth));
    return scene;
}

double shell_height(const Scene& scene) { return (scene.settings.radius - scene.settings.r_min) / scene.settings.num_shells; }

/// Shells under the ground of a column, with the ice and the lakes on its rock.
std::uint32_t top_shells(const Scene& scene, std::size_t column) {
    std::uint32_t shells = scene.settings.num_shells;
    while (!drawn_solid(scene.settings, cell_kind(scene, column, shells - 1))) --shells;
    return shells;
}

Vec3 middle(const Scene& scene, std::size_t column) {
    return scene.planet->columns()[column].surface.tri.vertex_centroid().normalized();
}

/// Column under a walker.
std::size_t column_of(const Scene& scene, const Walker& w) {
    const ViewSettings& s = scene.settings;
    const auto id = point_to_cell(w.up() * 0.85, s.depth, s.num_shells, s.radial_mode, s.r_min, s.radius);
    return *scene.planet->column_index(*id);
}

/// Two neighbours where the second is this many shells higher (lower if negative).
std::optional<std::pair<std::size_t, std::size_t>> find_step(const Scene& scene, int rise) {
    const auto& columns = scene.planet->columns();
    for (std::size_t c = 0; c < columns.size(); ++c) {
        for (const std::uint32_t n : columns[c].neighbors) {
            if (static_cast<int>(top_shells(scene, n)) - static_cast<int>(top_shells(scene, c)) == rise) {
                return std::pair<std::size_t, std::size_t>{c, n};
            }
        }
    }
    return std::nullopt;
}

/// Walks from the middle of a column towards that of its neighbour for a while
/// and tells whether it ever stood there.
bool reaches(const Scene& scene, std::size_t from, std::size_t to, bool jump) {
    Walker w(scene, from);
    const double low = w.feet(), high = Walker(scene, to).feet();
    for (int frame = 0; frame < 300; ++frame) {
        const std::size_t over = column_of(scene, w);
        if (over == to && w.on_ground()) return true;
        if (over != from && over != to) return false;  // round another way
        // Nor by the corner of a cell of a height in between.
        const bool on_either = std::abs(w.feet() - low) < 1e-9 || std::abs(w.feet() - high) < 1e-9;
        if (w.on_ground() && !on_either) return false;
        // Once over it, straight down.
        const Vec3 way = over == to ? Vec3{} : (middle(scene, to) - w.up()).normalized();
        w.move(scene, way, jump && over == from, 1.0 / 60.0);
    }
    return false;
}

}  // namespace

TEST_CASE(only_a_whole_planet_has_a_surface) {
    ViewSettings s = planet_settings(3);
    CHECK(surface_fits(s));
    s.explode = 0.5;
    CHECK(!surface_fits(s));
    CHECK(!surface_fits(ViewSettings{}));
}

TEST_CASE(land_columns_hold_no_water) {
    const Scene& scene = planet();
    const std::vector<std::size_t> land = land_columns(scene);
    CHECK(!land.empty());
    CHECK(land.size() < scene.planet->columns().size() / 2);
    bool dry = true;
    for (const std::size_t c : land) {
        for (std::uint32_t shell = 0; shell < scene.settings.num_shells; ++shell) {
            const procgen::CellKind kind = cell_kind(scene, c, shell);
            dry = dry && kind != procgen::CellKind::Sea && kind != procgen::CellKind::SeaIce &&
                  kind != procgen::CellKind::River && kind != procgen::CellKind::Lake;
        }
    }
    CHECK(dry);

    // Hiding the sea does not turn its floor into land.
    ViewSettings s = planet_settings(kRiverMinDepth);
    s.show_water = false;
    CHECK(land_columns(build_scene(s, &scene)) == land);

    s.config.voxels.sea = terrain::SeaLevel::ocean_fraction(1.0);
    CHECK(land_columns(build_scene(s, &scene)).empty());
}

TEST_CASE(a_walker_starts_on_top_of_its_column) {
    const Scene& scene = planet();
    bool on_top = true;
    for (std::size_t c = 0; c < scene.planet->columns().size(); c += 97) {
        const Walker w(scene, c);
        // Straight down there is the column's own ground, at the eye's height.
        const auto hit = pick(scene, w.eye(), w.up() * -1.0);
        on_top = on_top && hit && scene.cells[hit->cell_index].column == c &&
                 std::abs(hit->distance - w.eye_height()) < 1e-3;
        // And nothing over it.
        on_top = on_top && !pick(scene, w.eye(), w.up());
    }
    CHECK(on_top);
}

TEST_CASE(a_walker_climbs_one_shell_and_jumps_three) {
    const Scene& scene = planet();
    const auto& columns = scene.planet->columns();
    std::array<int, 7> tried{}, walked{}, jumped{};  // by height of the step
    for (std::size_t c = 0; c < columns.size(); ++c) {
        for (const std::uint32_t n : columns[c].neighbors) {
            const int rise = static_cast<int>(top_shells(scene, n)) - static_cast<int>(top_shells(scene, c));
            if (rise < 0 || rise >= static_cast<int>(tried.size())) continue;
            const auto r = static_cast<std::size_t>(rise);
            if (tried[r] >= 40) continue;
            ++tried[r];
            walked[r] += reaches(scene, c, n, false);
            jumped[r] += reaches(scene, c, n, true);
        }
    }
    for (std::size_t r = 0; r < tried.size(); ++r) {
        CHECK(tried[r] > 0);
        CHECK(r <= 1 ? walked[r] > tried[r] / 2 : walked[r] == 0);
        CHECK(r <= 3 ? jumped[r] > tried[r] / 2 : jumped[r] == 0);
    }
}

TEST_CASE(a_walker_falls_to_lower_ground) {
    const Scene& scene = planet();
    const auto step = find_step(scene, -4);
    CHECK(step.has_value());
    if (!step) return;
    Walker w(scene, step->first);
    const double high = w.feet();
    bool fell = false;
    for (int frame = 0; frame < 300 && !(fell && w.on_ground()); ++frame) {
        w.move(scene, (middle(scene, step->second) - w.up()).normalized(), false, 1.0 / 60.0);
        fell = fell || !w.on_ground();
    }
    CHECK(fell && w.on_ground());
    CHECK_NEAR(w.feet(), high - 4.0 * shell_height(scene), 1e-9);
}

TEST_CASE(a_jump_ends_where_it_began) {
    const Scene& scene = planet();
    Walker w(scene, land_columns(scene).front());
    const Vec3 up = w.up();
    const double ground = w.feet();
    double highest = ground;
    w.move(scene, {}, true, 1.0 / 60.0);
    CHECK(!w.on_ground());
    for (int frame = 0; frame < 120; ++frame) {
        w.move(scene, {}, false, 1.0 / 60.0);
        highest = std::max(highest, w.feet());
    }
    CHECK(w.on_ground() && w.feet() == ground);
    CHECK((w.up() - up).length() < 1e-12);
    CHECK(highest > ground + 3.0 * shell_height(scene));
    CHECK(highest < ground + 4.0 * shell_height(scene));
}

TEST_CASE(a_walker_never_enters_the_ground) {
    const Scene& scene = planet();
    Walker w(scene, land_columns(scene).front());
    bool out = true;
    for (int frame = 0; frame < 3000; ++frame) {
        const TangentFrame f = tangent_frame(w.up());
        const double turn = 0.005 * frame;
        // Also with frames of very different lengths.
        w.move(scene, f.north * std::cos(turn) + f.east * std::sin(turn), frame % 200 < 100,
               frame % 50 == 0 ? 0.5 : 0.016, frame % 300 < 150);
        const double top = scene.planet->grid().layers().boundary(top_shells(scene, column_of(scene, w)));
        out = out && w.feet() >= top - 1e-9 && w.eye().length() > top;
    }
    CHECK(out);
}

TEST_CASE(running_is_faster_but_climbs_no_more) {
    const Scene& scene = planet();
    // Across the middle of a column, before any wall.
    const std::size_t land = land_columns(scene).front();
    auto distance = [&](bool run) {
        Walker w(scene, land);
        const Vec3 from = w.up();
        w.move(scene, tangent_frame(from).north, false, 0.001, run);
        return (w.up() - from).length();
    };
    CHECK(distance(false) > 0.0);
    CHECK_NEAR(distance(true) / distance(false), Walker::kRunFactor, 1e-3);

    const auto step = find_step(scene, 2);
    CHECK(step.has_value());
    if (!step) return;
    Walker w(scene, step->first);
    const double low = w.feet();
    bool climbed = false;
    for (int frame = 0; frame < 300 && column_of(scene, w) == step->first; ++frame) {
        w.move(scene, (middle(scene, step->second) - w.up()).normalized(), false, 1.0 / 60.0, true);
        climbed = climbed || w.feet() > low + 1.5 * shell_height(scene);
    }
    CHECK(!climbed);
}

TEST_CASE(a_walker_settles_on_another_scene) {
    const Scene& scene = planet();
    Walker w(scene, land_columns(scene).front());
    const Vec3 up = w.up();
    w.settle(build_scene(planet_settings(3)));
    CHECK((w.up() - up).length() < 1e-12);
    w.settle(scene);
    CHECK(w.feet() == Walker(scene, land_columns(scene).front()).feet());
}
