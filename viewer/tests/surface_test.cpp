// Tests of where the surface camera stands and how it walks (no window or GPU required).
#include "refine.hpp"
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
    s.config.sea = terrain::SeaLevel::ocean_fraction(0.6);
    return s;
}

/// A scene with rivers.
const Scene& planet() {
    static const Scene scene = build_scene(planet_settings(kRiverMinDepth));
    return scene;
}

double shell_height(const Scene& scene) { return (scene.settings.radius - scene.settings.r_min) / scene.settings.num_shells; }

/// Shells under the top of what is drawn of a column.
std::uint32_t drawn_top(const Scene& scene, std::size_t column) {
    std::uint32_t shells = scene.settings.num_shells;
    while (!drawn_solid(scene.settings, cell_kind(scene, column, shells - 1))) --shells;
    return shells;
}

/// Cells of open water on the top of a column: sea, river or lake, not ice.
std::uint32_t open_water(const Scene& scene, std::size_t column) {
    std::uint32_t shells = drawn_top(scene, column), n = 0;
    while (shells > n) {
        const procgen::CellKind kind = cell_kind(scene, column, shells - n - 1);
        if (kind != procgen::CellKind::Sea && kind != procgen::CellKind::River && kind != procgen::CellKind::Lake) break;
        ++n;
    }
    return n;
}

bool deep(const Scene& scene, std::size_t column) { return open_water(scene, column) >= Walker::kDeepShells; }

/// Shells under the ground of a column, with the ice and the lakes on its
/// rock, but under deep water.
std::uint32_t top_shells(const Scene& scene, std::size_t column) {
    return drawn_top(scene, column) - (deep(scene, column) ? open_water(scene, column) : 0);
}

Vec3 middle(const Scene& scene, std::size_t column) {
    return scene.models.planet->columns()[column].surface.tri.vertex_centroid().normalized();
}

/// Column under a walker.
std::size_t column_of(const Scene& scene, const Walker& w) {
    const ViewSettings& s = scene.settings;
    const auto id = point_to_cell(w.up() * 0.85, s.depth, s.num_shells, s.radial_mode, s.r_min, s.radius);
    return *scene.models.planet->column_index(*id);
}

/// Two neighbours where the second is this many shells higher (lower if negative).
std::optional<std::pair<std::size_t, std::size_t>> find_step(const Scene& scene, int rise) {
    const auto& columns = scene.models.planet->columns();
    for (std::size_t c = 0; c < columns.size(); ++c) {
        if (deep(scene, c)) continue;
        for (const std::uint32_t n : columns[c].neighbors) {
            if (!deep(scene, n) && static_cast<int>(top_shells(scene, n)) - static_cast<int>(top_shells(scene, c)) == rise) {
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
    CHECK(land.size() < scene.models.planet->columns().size() / 2);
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

    s.config.sea = terrain::SeaLevel::ocean_fraction(1.0);
    CHECK(land_columns(build_scene(s, &scene)).empty());
}

TEST_CASE(a_walker_starts_on_top_of_its_column) {
    const Scene& scene = planet();
    bool on_top = true;
    for (std::size_t c = 0; c < scene.models.planet->columns().size(); c += 97) {
        if (deep(scene, c)) continue;  // under the water, on its bottom
        const Walker w(scene, c);
        // Straight down there is the column's own ground, at the eye's height.
        const auto hit = pick(scene, w.eye(), w.up() * -1.0);
        on_top = on_top && hit && scene.geometry.cells[hit->cell_index].column == c &&
                 std::abs(hit->distance - w.eye_height()) < 1e-3;
        // And nothing over it.
        on_top = on_top && !pick(scene, w.eye(), w.up());
    }
    CHECK(on_top);
}

TEST_CASE(a_walker_climbs_one_shell_and_jumps_three) {
    const Scene& scene = planet();
    const auto& columns = scene.models.planet->columns();
    std::array<int, 7> tried{}, walked{}, jumped{};  // by height of the step
    for (std::size_t c = 0; c < columns.size(); ++c) {
        if (deep(scene, c)) continue;
        for (const std::uint32_t n : columns[c].neighbors) {
            if (deep(scene, n)) continue;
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
        const double top = scene.models.planet->grid().layers().boundary(top_shells(scene, column_of(scene, w)));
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

TEST_CASE(a_walker_floats_and_dives_in_deep_water) {
    const Scene& scene = planet();
    const RadialLayers& layers = scene.models.planet->grid().layers();
    // The middle of a sea deep enough to dive, with sea all round.
    std::optional<std::size_t> sea;
    const auto& columns = scene.models.planet->columns();
    for (std::size_t c = 0; c < columns.size() && !sea; ++c) {
        bool all = open_water(scene, c) >= 4;
        for (const std::uint32_t n : columns[c].neighbors) all = all && open_water(scene, n) >= 4;
        if (all) sea = c;
    }
    CHECK(sea.has_value());
    if (!sea) return;
    const double surface = layers.boundary(drawn_top(scene, *sea));
    const double bottom = layers.boundary(top_shells(scene, *sea));
    Walker w(scene, *sea);
    CHECK(w.in_water());
    CHECK_NEAR(w.feet(), bottom, 1e-12);  // it starts on the bottom
    auto swim = [&](double way, int frames) {
        bool above_bottom = true;
        for (int frame = 0; frame < frames; ++frame) {
            w.move(scene, {}, false, 1.0 / 60.0, false, way);
            above_bottom = above_bottom && w.feet() >= bottom - 1e-9;
        }
        return above_bottom;
    };
    // Left alone, it floats up, with the eye over the surface and no higher
    // (given time enough for the deepest of the planets' seas).
    constexpr int kFrames = 1800;
    CHECK(swim(0.0, kFrames));
    CHECK(w.in_water() && !w.under_water());
    CHECK(w.eye().length() > surface && w.eye().length() < surface + shell_height(scene));
    // Diving, it goes under, down to the bottom and not through it.
    CHECK(swim(-1.0, kFrames));
    CHECK(w.under_water());
    CHECK_NEAR(w.feet(), bottom, 1e-9);
    // And it comes up again.
    CHECK(swim(0.0, kFrames));
    CHECK(!w.under_water());
}

TEST_CASE(shallow_water_is_ground) {
    const Scene& scene = planet();
    const auto& columns = scene.models.planet->columns();
    std::size_t tried = 0;
    bool on_top = true;
    for (std::size_t c = 0; c < columns.size() && tried < 20; ++c) {
        if (open_water(scene, c) != 1) continue;
        ++tried;
        const Walker w(scene, c);
        on_top = on_top && !w.in_water() && w.on_ground() &&
                 w.feet() == scene.models.planet->grid().layers().boundary(drawn_top(scene, c));
    }
    CHECK(tried > 0);
    CHECK(on_top);
}

TEST_CASE(walker_stands_on_the_finer_cells) {
    const Scene& scene = planet();
    const terrain::VoxelPlanet& planet_model = *scene.models.planet;
    const RadialLayers& layers = planet_model.grid().layers();
    const std::vector<std::size_t> land = land_columns(scene);
    CHECK(!land.empty());
    // Where the finer cells of its column are higher and lower than it.
    std::size_t moved = 0;
    for (std::size_t i = 0; i < land.size() && moved < 5; i += 7) {
        const std::size_t column = land[i];
        Walker walker(scene, column);
        const double coarse = walker.feet();
        walker.set_finer(scene, 3);
        CHECK(walker.finer() == 3);
        // Let it fall onto lower ground.
        walker.move(scene, {}, false, 2.0);
        const Vec3 up = walker.up();
        const SphericalTri cell = surface_triangle(locate_surface(up, planet_model.grid().depth() + 3));
        const int rock = finer_rock(planet_model, column, cell);
        // On the finer ground there (or a neighbour's under the body, higher).
        const double finer = layers.boundary(static_cast<std::uint32_t>(
            std::clamp(static_cast<int>(top_shells(scene, column)) + rock, 1, static_cast<int>(layers.num_shells()))));
        CHECK(walker.feet() >= finer - 1e-9);
        CHECK(walker.on_ground());
        if (rock != 0) ++moved;
        // Back on the planet's cells: on its column's ground again (or under the body's).
        walker.set_finer(scene, 0);
        walker.move(scene, {}, false, 2.0);
        CHECK(walker.feet() >= coarse - 1e-9);
    }
    CHECK(moved > 0);
}
