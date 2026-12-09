// Sphorex viewer — building the scene: the planet, the visible cells and
// their triangles.

#include "scene.hpp"
#include "scene_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace sphorex::viewer {

namespace {

bool passes_cut(HemisphereCut cut, const Vec3& p) {
    switch (cut) {
        case HemisphereCut::None: return true;
        case HemisphereCut::PositiveX: return p.x <= 0.0;
        case HemisphereCut::PositiveY: return p.y <= 0.0;
        case HemisphereCut::PositiveZ: return p.z <= 0.0;
    }
    return true;
}

ViewSettings sanitized(ViewSettings s) {
    s.depth = std::clamp(s.depth, 0, kMaxDepth);
    s.num_shells = std::clamp<std::uint32_t>(s.num_shells, 1, kMaxShells);
    s.tessellation = std::clamp(s.tessellation, 1, 16);
    s.explode = std::clamp(s.explode, 0.0, 3.0);
    s.shrink = std::clamp(s.shrink, 0.05, 1.0);
    if (s.shell_filter >= static_cast<int>(s.num_shells)) s.shell_filter = -1;
    s.config.tectonics.plate_count = std::clamp(s.config.tectonics.plate_count, 2, 255);
    s.config.tectonics.continental_fraction = std::clamp(s.config.tectonics.continental_fraction, 0.0, 1.0);
    if (s.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction) s.config.voxels.sea.value = std::clamp(s.config.voxels.sea.value, 0.0, 1.0);
    s.glacial_kyr = std::clamp(s.glacial_kyr, 0.0, 1000.0);
    return s;
}

}  // namespace

void apply_planet_grid_defaults(ViewSettings& settings) {
    settings.depth = 7;
    settings.num_shells = 70;  // the relief and the sky above it, about 0.4 km a shell
    settings.radial_mode = RadialMode::Linear;
    settings.r_min = 0.7;
    settings.radius = 1.0;
    settings.shell_filter = -1;
    settings.color_mode = ColorMode::Terrain;
}

procgen::PlanetConfig planet_config(const ViewSettings& s) {
    procgen::PlanetConfig c = s.config;
    c.voxels.grid = {s.radius, s.r_min, s.num_shells, s.radial_mode, s.depth};
    return c;
}

void set_planet_config(ViewSettings& s, const procgen::PlanetConfig& c) {
    s.config = c;
    s.radius = c.voxels.grid.radius;
    s.r_min = c.voxels.grid.r_min;
    s.num_shells = c.voxels.grid.num_shells;
    s.radial_mode = c.voxels.grid.radial_mode;
    s.depth = c.voxels.grid.depth;
}

std::shared_ptr<const procgen::VoxelPlanet> build_planet(const ViewSettings& s) {
    const procgen::PlanetConfig c = planet_config(s);
    const procgen::TectonicPlanet tectonics(c.tectonics);
    return std::make_shared<const procgen::VoxelPlanet>(tectonics, c.voxels);
}

bool same_terrain(const procgen::PlanetConfig& a, const procgen::PlanetConfig& b) {
    // The plates and the vertical mapping; the sea only floods the terrain.
    procgen::VoxelPlanetParams voxels = a.voxels;
    voxels.sea = b.voxels.sea;
    return a.tectonics == b.tectonics && voxels == b.voxels;
}

bool same_climate(const procgen::PlanetConfig& a, const procgen::PlanetConfig& b, bool ice_age) {
    // The climate depends on the land and the sea, the star and its own
    // parameters: on every planet parameter but the looks of the clouds and
    // the rivers (they follow the climate, not the other way round), and the
    // ice age's when there is none.
    procgen::PlanetConfig c = a;
    c.clouds = b.clouds;
    c.rivers = b.rivers;
    if (!ice_age) c.glacial = b.glacial;
    return c == b;
}

std::size_t triangles_per_cell(int k, const CellFaces& faces, bool to_centre) {
    const auto kk = static_cast<std::size_t>(k);
    // Caps: k² each. Walls: k quads each; with r_inner == 0 one triangle of each
    // quad collapses onto the origin and is dropped.
    const std::size_t caps = (faces.outer ? 1u : 0u) + (faces.inner && !to_centre ? 1u : 0u);
    const auto walls = static_cast<std::size_t>(std::count(faces.walls.begin(), faces.walls.end(), true));
    return caps * kk * kk + walls * kk * (to_centre ? 1u : 2u);
}

int useful_tessellation(int depth, int requested) {
    // The base triangles are congruent: one stands for the whole grid.
    double edge = 0.0;
    for (const SphericalTri& t : subdivide(base_triangle(0), depth)) {
        for (const double length : t.edge_lengths()) edge = std::max(edge, length);
    }
    int k = 1;
    while (k < requested && 1.0 - std::cos(0.5 * edge / k) > kMaxSag) ++k;
    return k;
}

namespace {

/// Whether the view shows the column of a surface cell: its octant is on and
/// the cut leaves it (a triangle never crosses the planes of the cuts).
bool shows_column(const ViewSettings& s, const SurfaceCell& c) {
    return ((s.octant_mask >> c.id.octant()) & 1u) != 0 && passes_cut(s.cut, c.tri.vertex_centroid());
}

/// The faces of cell `shell` of column `c` to draw: every one if the cells
/// are pulled apart, else those that no cell across them covers.
/// `covers(column, shell)` tells which cells of the grid do.
template <class Covers>
CellFaces faces_in_sight(const ViewSettings& s, std::size_t c, const std::array<std::uint32_t, 3>& neighbors,
                         std::uint32_t shell, Covers&& covers) {
    if (s.explode > 0.0 || s.shrink < 1.0) return {};
    CellFaces faces;
    faces.outer = shell + 1 >= s.num_shells || !covers(c, shell + 1);
    faces.inner = shell == 0 || !covers(c, shell - 1);
    for (std::size_t e = 0; e < 3; ++e) faces.walls[e] = !covers(neighbors[e], shell);
    return faces;
}

/// Adds a cell to the visible ones, with its display transform.
void add_visible_cell(Scene& scene, SceneCell sc, std::uint32_t shell) {
    const ViewSettings& s = scene.settings;
    sc.pivot = sc.cell.centroid();
    // Explosion: outer shells move further, so shells separate
    // radially and neighbouring columns separate laterally.
    sc.offset = sc.pivot.normalized() *
                (s.explode * s.radius * static_cast<double>(shell + 1) / static_cast<double>(s.num_shells));
    sc.shrink = s.shrink;
    scene.cells.push_back(sc);
    if (scene.cells.size() > kMaxVisibleCells) {
        throw std::length_error("too many visible cells for the viewer");
    }
}

/// The climate and its precipitation, or the ice age that ends in them:
/// the previous ones when nothing they depend on changed, else solved
/// (from the previous climate when only the sea moved).
void build_climate(Scene& scene, const procgen::PlanetConfig& config, const Scene* previous,
                   const std::optional<procgen::PlanetConfig>& before) {
    const ViewSettings& s = scene.settings;
    const bool ice_age = s.glacial_kyr > 0.0;
    const bool same = before && previous->climate && same_climate(*before, config, ice_age);
    if (ice_age) {
        // An ice age: go on from the previous one when it is not ahead.
        const double years = 1000.0 * s.glacial_kyr;
        std::shared_ptr<procgen::Glaciation> glaciation;
        if (same && previous->glaciation && previous->glaciation->years() <= years) {
            glaciation = std::make_shared<procgen::Glaciation>(*previous->glaciation);
        } else {
            glaciation = std::make_shared<procgen::Glaciation>(scene.planet, *scene.star_system, config.climate,
                                                               config.glacial, config.precipitation);
        }
        glaciation->advance(years - glaciation->years());
        scene.star_system.emplace(glaciation->star_params());
        scene.climate = glaciation->shared_climate();
        scene.precipitation = glaciation->shared_precipitation();
        scene.glaciation = std::move(glaciation);
    } else if (same && !previous->glaciation) {
        scene.climate = previous->climate;
        scene.precipitation = previous->precipitation;
    } else {
        // The climate with its clouds. When only the sea moved, the
        // previous climate and clouds are a close starting point (same
        // star, same parameters): much faster.
        procgen::PlanetConfig sea_only = before ? *before : config;
        sea_only.voxels.sea = config.voxels.sea;
        const bool warm = before && previous->climate && previous->precipitation && !previous->glaciation &&
                          same_climate(sea_only, config, ice_age);
        const procgen::CloudyClimate start{warm ? previous->climate : nullptr,
                                           warm ? previous->precipitation : nullptr};
        const procgen::CloudyClimate solved = procgen::solve_cloudy_climate(
            *scene.planet, *scene.star_system, config.climate, config.precipitation, warm ? &start : nullptr);
        scene.climate = solved.climate;
        scene.precipitation = solved.precipitation;
    }
    // An ice age with the snowfall formula has no precipitation of its
    // own: solve one for its climate (shown, but not fed back).
    if (!scene.precipitation) {
        scene.precipitation = std::make_shared<const procgen::Precipitation>(*scene.climate, *scene.star_system,
                                                                             config.precipitation);
    }
}

/// The planet and what is built on it (star, climate or ice age,
/// precipitation, clouds and rivers), each taken from `previous` when
/// nothing it depends on changed.
void build_planet_layers(Scene& scene, const Scene* previous) {
    const ViewSettings& s = scene.settings;
    const procgen::PlanetConfig config = planet_config(s);
    // The configuration of the previous planet, if there is one.
    const std::optional<procgen::PlanetConfig> before =
        previous && previous->planet ? std::optional(planet_config(previous->settings)) : std::nullopt;

    if (before && same_terrain(*before, config)) {
        // Only the sea changed: keep the terrain, move the water.
        auto planet = std::make_shared<procgen::VoxelPlanet>(*previous->planet);
        planet->set_sea_level(config.voxels.sea);
        scene.planet = std::move(planet);
    } else {
        scene.planet = build_planet(s);
    }
    scene.star_system.emplace(config.star_system, config.tectonics.seed);
    build_climate(scene, config, previous, before);
    // An ice age holds water in its ice sheets: the sea is lower than the
    // one its climate was solved with, and the rivers run on over the shelf
    // it uncovers to the coast of the ice age (the climate there is the
    // sea's). The sea moves in whole shells: a drop under half a shell
    // leaves it where it was.
    if (scene.glaciation && scene.glaciation->sea_level_change_m() < 0.0) {
        auto lowered = std::make_shared<procgen::VoxelPlanet>(*scene.planet);
        lowered->set_sea_level(procgen::SeaLevel::at_elevation(scene.planet->sea_level_km() +
                                                                scene.glaciation->sea_level_change_m() / 1000.0));
        scene.planet = std::move(lowered);
    }

    // The clouds of that precipitation, drawn from the planet's seed: the
    // previous ones when nothing they depend on changed.
    if (before && previous->clouds && previous->precipitation == scene.precipitation &&
        before->tectonics.seed == config.tectonics.seed && before->clouds == config.clouds) {
        scene.clouds = previous->clouds;
    } else {
        scene.clouds = std::make_shared<const procgen::CloudField>(scene.climate, scene.precipitation, config.clouds,
                                                                   config.tectonics.seed);
    }
    // The rivers of that precipitation on this planet: the previous ones
    // when the precipitation is the same (then so are the land and sea).
    // They run on the previous planet, so it takes the place of the copy
    // just made: the cells check that both are the same planet.
    if (previous && previous->rivers && previous->precipitation == scene.precipitation &&
        previous->rivers->params() == config.rivers && &previous->rivers->planet() == previous->planet.get()) {
        scene.planet = previous->planet;
        scene.rivers = previous->rivers;
    } else {
        scene.rivers =
            std::make_shared<const procgen::Rivers>(scene.planet, scene.climate, scene.precipitation, config.rivers);
    }
    // What every cell holds: the rivers take over cells when they fit, and
    // the ice sheets and the sea ice (at t = 0, as the colours) theirs; the
    // clouds come with update_clouds().
    scene.planet_cells.emplace(scene.planet, rivers_fit(s) ? scene.rivers : nullptr, scene.clouds, scene.climate);
    scene.planet_cells->set_sea_ice(0.0);
    build_cloud_layer(scene, previous);
}

/// The planet's visible cells: rock and water, and without a cut or a shell
/// filter only those exposed to the air.
void select_planet_cells(Scene& scene, const SphorexGrid& grid) {
    const ViewSettings& s = scene.settings;
    const std::vector<double> rain = rain_field(scene, s.color_mode, 0.0);
    const procgen::VoxelPlanet& planet = *scene.planet;
    const auto& columns = planet.columns();
    // The solid cells (rock, water...) are drawn; the gases (air, clouds)
    // are not. Without a cut or a shell filter only the exposed ones can be
    // seen: next to a cell that is not drawn, above or to a side.
    const procgen::PlanetCells& cells = *scene.planet_cells;
    const std::uint32_t num_shells = cells.num_shells();
    auto solid = [&](std::size_t c, std::uint32_t shell) {
        return shell < num_shells && drawn_solid(s, cells.kind(c, shell));
    };
    const bool everything = s.cut != HemisphereCut::None || s.shell_filter >= 0;
    std::vector<bool> shown(columns.size());
    for (std::size_t c = 0; c < columns.size(); ++c) shown[c] = shows_column(s, columns[c].surface);
    // A solid cell in the view covers its neighbours' faces, even one left out
    // because nothing exposes it. The seasons freeze the sea but change no
    // solid cell into a gas, so the faces stay right as the time runs.
    auto covers = [&](std::size_t c, std::uint32_t shell) {
        return shown[c] && (s.shell_filter < 0 || shell == static_cast<std::uint32_t>(s.shell_filter)) &&
               solid(c, shell);
    };
    for (std::size_t ci = 0; ci < columns.size(); ++ci) {
        const procgen::Column& col = columns[ci];
        if (!shown[ci]) continue;
        for (std::uint32_t shell = 0; shell < num_shells; ++shell) {
            if (s.shell_filter >= 0 && shell != static_cast<std::uint32_t>(s.shell_filter)) continue;
            if (!solid(ci, shell)) continue;
            const bool exposed = !solid(ci, shell + 1) || !solid(col.neighbors[0], shell) ||
                                 !solid(col.neighbors[1], shell) || !solid(col.neighbors[2], shell);
            if (!everything && !exposed) continue;
            const auto [ri, ro] = grid.layers().shell_interval(shell);
            SceneCell sc;
            sc.cell = SphorexCell{col.surface.id.with_shell(shell), col.surface.tri, ri, ro};
            sc.column = static_cast<std::uint32_t>(ci);
            sc.faces = faces_in_sight(s, ci, col.neighbors, shell, covers);
            sc.color = planet_cell_display_color(scene, ci, shell, 0.0, rain);
            add_visible_cell(scene, sc, shell);
        }
    }
}

/// The grid's visible cells (octant mask, shell filter, hemisphere cut).
void select_grid_cells(Scene& scene, const SphorexGrid& grid) {
    const ViewSettings& s = scene.settings;
    const std::vector<SurfaceCell> surface = surface_cells(s.depth);
    std::vector<bool> shown(surface.size());
    std::vector<std::array<std::uint32_t, 3>> neighbors(surface.size());
    for (std::size_t c = 0; c < surface.size(); ++c) {
        shown[c] = shows_column(s, surface[c]);
        const std::array<CellId, 3> across = edge_neighbors(surface[c].id);
        for (std::size_t e = 0; e < 3; ++e) neighbors[c][e] = static_cast<std::uint32_t>(surface_index(across[e]));
    }
    auto covers = [&](std::size_t c, std::uint32_t shell) {
        return shown[c] && (s.shell_filter < 0 || shell == static_cast<std::uint32_t>(s.shell_filter));
    };
    const std::size_t per_base = surface.size() / CellId::kNumBaseTriangles;
    for (std::size_t first = 0; first < surface.size(); first += per_base) {
        for (std::uint32_t shell = 0; shell < s.num_shells; ++shell) {
            if (s.shell_filter >= 0 && shell != static_cast<std::uint32_t>(s.shell_filter)) continue;
            const auto [ri, ro] = grid.layers().shell_interval(shell);
            for (std::size_t c = first; c < first + per_base; ++c) {
                if (!shown[c]) continue;
                SceneCell sc;
                sc.cell = SphorexCell{surface[c].id.with_shell(shell), surface[c].tri, ri, ro};
                sc.color = cell_color(sc.cell.id, s.color_mode, s.num_shells);
                sc.faces = faces_in_sight(s, c, neighbors[c], shell, covers);
                add_visible_cell(scene, sc, shell);
            }
        }
    }
}

/// Triangles of the cells' meshes at tessellation k.
std::size_t estimate_triangles(const std::vector<SceneCell>& cells, int k) {
    std::size_t total = 0;
    for (const SceneCell& c : cells) total += triangles_per_cell(k, c.faces, c.cell.r_inner <= 0.0);
    return total;
}

/// The triangle soup of the cells at scene.tessellation_used, with each
/// cell's display transform, and the cells' triangle ranges and bounds.
void build_mesh(Scene& scene) {
    const std::size_t estimated = estimate_triangles(scene.cells, scene.tessellation_used);
    scene.positions.reserve(estimated * 9);
    scene.normals.reserve(estimated * 9);
    scene.colors.reserve(estimated * 12);

    MeshOptions options;
    options.tessellation = scene.tessellation_used;
    for (SceneCell& sc : scene.cells) {
        options.include_outer_cap = sc.faces.outer;
        options.include_inner_cap = sc.faces.inner;
        options.side_walls = sc.faces.walls;
        const MeshData mesh = build_cell_mesh(sc.cell, options);
        sc.first_triangle = scene.triangle_count();
        sc.triangle_count = mesh.triangle_count();
        sc.bound_center = sc.to_display(sc.pivot);
        double bound2 = 0.0;
        for (const std::uint32_t idx : mesh.indices) {
            const Vec3 p = sc.to_display(mesh.positions[idx]);
            const Vec3& n = mesh.normals[idx];
            scene.positions.insert(scene.positions.end(),
                                   {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
            scene.normals.insert(scene.normals.end(),
                                 {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)});
            scene.colors.insert(scene.colors.end(), {sc.color.r, sc.color.g, sc.color.b, sc.color.a});
            bound2 = std::max(bound2, (p - sc.bound_center).length_squared());
        }
        sc.bound_radius = std::sqrt(bound2) * (1.0 + 1e-9) + 1e-12;
    }
}

}  // namespace

Scene build_scene(const ViewSettings& requested, const Scene* previous) {
    const ViewSettings s = sanitized(requested);
    const SphorexGrid grid({s.radius, s.r_min, s.num_shells, s.radial_mode, s.depth});

    Scene scene;
    scene.settings = s;
    scene.cells_per_shell = grid.surface_cell_count();
    scene.total_cells = grid.cell_count();

    // 1) The planet, if shown, and the visible cells.
    if (s.planet) {
        build_planet_layers(scene, previous);
        select_planet_cells(scene, grid);
    } else {
        select_grid_cells(scene, grid);
    }

    // 2) The largest tessellation that shows and fits the triangle budget.
    int k = useful_tessellation(s.depth, s.tessellation);
    while (k > 1 && estimate_triangles(scene.cells, k) > kTriangleBudget) --k;
    scene.tessellation_used = k;

    // 3) The triangle soup.
    build_mesh(scene);
    return scene;
}

}  // namespace sphorex::viewer
