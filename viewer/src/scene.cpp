// Sphorex Viewer — building the scene: the planet, the visible cells and
// their triangles.

#include "scene.hpp"

#include "scene_colors.hpp"
#include "scene_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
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
    if (s.config.sea.mode == terrain::SeaLevel::Mode::OceanFraction) s.config.sea.value = std::clamp(s.config.sea.value, 0.0, 1.0);
    s.glacial_kyr = std::clamp(s.glacial_kyr, 0.0, 1000.0);
    return s;
}

}  // namespace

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

/// Throws std::length_error if the scene would show more than kMaxVisibleCells.
void check_visible_cells(std::size_t count) {
    if (count > kMaxVisibleCells) throw std::length_error("too many visible cells for the viewer");
}

/// Adds a cell to the visible ones, with its display transform.
void add_visible_cell(Scene& scene, SceneCell sc, std::uint32_t shell, Rgba color) {
    const ViewSettings& s = scene.settings;
    sc.pivot = sc.cell.centroid();
    // Explosion: outer shells move further, so shells separate
    // radially and neighbouring columns separate laterally.
    sc.offset = sc.pivot.normalized() *
                (s.explode * s.radius * static_cast<double>(shell + 1) / static_cast<double>(s.num_shells));
    sc.shrink = s.shrink;
    scene.geometry.cells.push_back(sc);
    scene.colors.push_back(color);
    check_visible_cells(scene.geometry.cells.size());
}

/// How often (in columns or cells) the long loops report their progress and
/// see whether they are to stop.
constexpr std::size_t kProgressEvery = 4096;

/// The planet's models, reusing those of `previous`.
void build_planet_models(Scene& scene, const Scene* previous, ProgressSpan progress) {
    const ViewSettings& s = scene.settings;
    scene.models = procgen::build_planet_models(planet_config(s), 1000.0 * s.glacial_kyr,
                                                previous ? &previous->models : nullptr, progress);
}

/// What every cell of the planet holds, and the cells of its clouds.
void build_planet_layers(Scene& scene, const Scene* previous) {
    const ViewSettings& s = scene.settings;
    // The rivers take over cells when they fit, and the ice sheets and the
    // sea ice (at t = 0, as the colours) theirs; the clouds come with
    // update_clouds().
    scene.planet_cells.emplace(scene.models.planet, rivers_fit(s) ? scene.models.rivers : nullptr, scene.models.clouds,
                               scene.models.climate.shared_map());
    scene.planet_cells->set_sea_ice(0.0);
    build_cloud_layer(scene, previous);
}

/// The planet's visible cells: rock and water, and without a cut or a shell
/// filter only those exposed to the air.
void select_planet_cells(Scene& scene, const Grid& grid, ProgressSpan progress) {
    const ViewSettings& s = scene.settings;
    const std::vector<double> rain = rain_field(scene, s.color_mode, 0.0);
    const terrain::VoxelPlanet& planet = *scene.models.planet;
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
    // A solid cell hides the faces of a cell next to it, but water only those
    // of water: the ground is seen through it.
    auto hides = [&](std::size_t c, std::uint32_t shell, bool water) {
        return solid(c, shell) && (water || !drawn_as_water(cells.kind(c, shell)));
    };
    // A solid cell in the view covers its neighbours' faces, even one left out
    // because nothing exposes it. The seasons freeze the sea but change no
    // solid cell into a gas, nor water into anything else, so the faces stay
    // right as the time runs.
    auto in_view = [&](std::size_t c, std::uint32_t shell) {
        return shown[c] && (s.shell_filter < 0 || shell == static_cast<std::uint32_t>(s.shell_filter));
    };
    // The water after the rest, to be drawn over it.
    for (const bool water : {false, true}) {
        if (water) scene.geometry.first_water_cell = scene.geometry.cells.size();
        auto covers = [&](std::size_t c, std::uint32_t shell) { return in_view(c, shell) && hides(c, shell, water); };
        // The water's pass, over fewer cells, takes about a third of the time.
        const ProgressSpan pass = water ? progress.part(0.75, 1.0) : progress.part(0.0, 0.75);
        for (std::size_t ci = 0; ci < columns.size(); ++ci) {
            if (ci % kProgressEvery == 0) {
                pass.check();
                pass.report(static_cast<double>(ci) / static_cast<double>(columns.size()));
            }
            const terrain::Column& col = columns[ci];
            if (!shown[ci]) continue;
            for (std::uint32_t shell = 0; shell < num_shells; ++shell) {
                if (s.shell_filter >= 0 && shell != static_cast<std::uint32_t>(s.shell_filter)) continue;
                if (!solid(ci, shell) || drawn_as_water(cells.kind(ci, shell)) != water) continue;
                // Also from under it: ice over a river shows its underside through it.
                const bool exposed = !hides(ci, shell + 1, water) || (shell > 0 && !hides(ci, shell - 1, water)) ||
                                     !hides(col.neighbors[0], shell, water) || !hides(col.neighbors[1], shell, water) ||
                                     !hides(col.neighbors[2], shell, water);
                if (!everything && !exposed) continue;
                const auto [ri, ro] = grid.layers().shell_interval(shell);
                SceneCell sc;
                sc.cell = VolumeCell{col.surface.id.with_shell(shell), col.surface.tri, ri, ro};
                sc.column = static_cast<std::uint32_t>(ci);
                sc.faces = faces_in_sight(s, ci, col.neighbors, shell, covers);
                if (water) {
                    std::uint32_t below = shell;
                    while (below > 0 && solid(ci, below - 1) && drawn_as_water(cells.kind(ci, below - 1))) --below;
                    sc.water_shells = static_cast<std::uint8_t>(std::min<std::uint32_t>(shell + 1 - below, SceneCell::kMaxWaterShells));
                }
                add_visible_cell(scene, sc, shell, planet_cell_display_color(scene, ColumnIndex{ci}, shell, 0.0, rain));
            }
        }
    }
}

/// The grid's visible cells (octant mask, shell filter, hemisphere cut).
void select_grid_cells(Scene& scene, const Grid& grid, ProgressSpan progress) {
    const ViewSettings& s = scene.settings;
    // Its surface cells, with their neighbours.
    const SurfaceTiling tiling(s.depth);
    const std::vector<SurfaceCell>& surface = tiling.cells();
    std::vector<bool> shown(surface.size());
    for (std::size_t c = 0; c < surface.size(); ++c) shown[c] = shows_column(s, surface[c]);
    auto covers = [&](std::size_t c, std::uint32_t shell) {
        return shown[c] && (s.shell_filter < 0 || shell == static_cast<std::uint32_t>(s.shell_filter));
    };
    // Every shown cell of every shell in the filter: known before any is built.
    const auto columns = static_cast<std::size_t>(std::count(shown.begin(), shown.end(), true));
    const std::size_t visible = columns * (s.shell_filter >= 0 ? 1u : s.num_shells);
    check_visible_cells(visible);
    scene.geometry.cells.reserve(visible);
    scene.colors.reserve(visible);
    const std::size_t per_base = surface.size() / CellId::kNumBaseTriangles;
    for (std::size_t first = 0; first < surface.size(); first += per_base) {
        progress.check();
        progress.report(static_cast<double>(first) / static_cast<double>(surface.size()));
        for (std::uint32_t shell = 0; shell < s.num_shells; ++shell) {
            if (s.shell_filter >= 0 && shell != static_cast<std::uint32_t>(s.shell_filter)) continue;
            const auto [ri, ro] = grid.layers().shell_interval(shell);
            for (std::size_t c = first; c < first + per_base; ++c) {
                if (!shown[c]) continue;
                SceneCell sc;
                sc.cell = VolumeCell{surface[c].id.with_shell(shell), surface[c].tri, ri, ro};
                sc.faces = faces_in_sight(s, c, tiling.neighbors(c), shell, covers);
                add_visible_cell(scene, sc, shell, cell_color(sc.cell.id, s.color_mode, s.num_shells));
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
void build_mesh(Scene& scene, ProgressSpan progress) {
    const std::size_t estimated = estimate_triangles(scene.geometry.cells, scene.geometry.tessellation_used);
    scene.geometry.positions.reserve(estimated * 9);
    scene.geometry.normals.reserve(estimated * 9);

    MeshOptions options;
    options.tessellation = scene.geometry.tessellation_used;
    for (std::size_t i = 0; i < scene.geometry.cells.size(); ++i) {
        if (i % kProgressEvery == 0) {
            progress.check();
            progress.report(static_cast<double>(i) / static_cast<double>(scene.geometry.cells.size()));
        }
        SceneCell& sc = scene.geometry.cells[i];
        options.include_outer_cap = sc.faces.outer;
        options.include_inner_cap = sc.faces.inner;
        options.side_walls = sc.faces.walls;
        const MeshData mesh = build_cell_mesh(sc.cell, options);
        sc.first_triangle = scene.geometry.triangle_count();
        sc.triangle_count = mesh.triangle_count();
        sc.bound_center = sc.to_display(sc.pivot);
        double bound2 = 0.0;
        for (const std::uint32_t idx : mesh.indices) {
            const Vec3 p = sc.to_display(mesh.positions[idx]);
            const Vec3& n = mesh.normals[idx];
            scene.geometry.positions.insert(scene.geometry.positions.end(),
                                   {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
            scene.geometry.normals.insert(scene.geometry.normals.end(),
                                 {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)});
            bound2 = std::max(bound2, (p - sc.bound_center).length_squared());
        }
        sc.bound_radius = std::sqrt(bound2) * (1.0 + 1e-9) + 1e-12;
    }
}

/// Groups the cells for pick(), once they have their bounds.
void build_cell_blocks(Scene& scene) {
    for (std::size_t first = 0; first < scene.geometry.cells.size(); first += CellBlock::kCells) {
        CellBlock block;
        block.first = first;
        block.end = std::min(first + CellBlock::kCells, scene.geometry.cells.size());
        const std::span<const SceneCell> cells = std::span(scene.geometry.cells).subspan(first, block.end - first);
        for (const SceneCell& c : cells) block.bound_center = block.bound_center + c.bound_center;
        block.bound_center = block.bound_center / static_cast<double>(cells.size());
        for (const SceneCell& c : cells) {
            block.bound_radius =
                std::max(block.bound_radius, (c.bound_center - block.bound_center).length() + c.bound_radius);
        }
        block.bound_radius = block.bound_radius * (1.0 + 1e-9) + 1e-12;
        scene.geometry.cell_blocks.push_back(block);
    }
}


/// What each stage of build_scene() takes (see scene_cost()), as measured.
struct SceneCosts {
    double models = 0.0;        ///< procgen::build_planet_models()
    double planet_cells = 0.0;  ///< what every cell holds
    double select = 0.0;        ///< the visible cells
    double mesh = 0.0;          ///< their triangles

    [[nodiscard]] double total() const { return models + planet_cells + select + mesh; }
};

/// Thousands of columns of the grid.
double thousand_columns(const ViewSettings& s) {
    return 48.0 * std::ldexp(1.0, std::clamp(s.depth, 0, kMaxDepth)) / 1000.0;
}

SceneCosts scene_costs(const ViewSettings& s) {
    const double columns = thousand_columns(s);
    SceneCosts costs;
    if (s.planet) {
        costs.models = procgen::planet_models_cost(planet_config(s), 1000.0 * s.glacial_kyr);
        costs.planet_cells = 0.8 * columns;
        costs.select = 3.5 * columns;
        costs.mesh = 1.0 * columns;
    } else {
        // Every cell of the grid may be drawn.
        const double cells = columns * static_cast<double>(std::max<std::uint32_t>(s.num_shells, 1));
        costs.select = 0.1 * cells;
        costs.mesh = 0.2 * cells;
    }
    return costs;
}

}  // namespace

Scene build_scene(const ViewSettings& requested, const Scene* previous, ProgressSpan progress) {
    const ViewSettings s = sanitized(requested);
    const SceneCosts costs = scene_costs(s);
    ProgressStages stages(progress, costs.total());
    const Grid grid({s.radius, s.r_min, s.num_shells, s.radial_mode, s.depth});

    Scene scene;
    scene.settings = s;
    scene.geometry.cells_per_shell = grid.surface_cell_count();
    scene.geometry.total_cells = grid.cell_count();

    // 1) The planet, if shown, and the visible cells.
    if (s.planet) {
        build_planet_models(scene, previous, stages.next(nullptr, costs.models));
        stages.next("planet cells", costs.planet_cells);
        build_planet_layers(scene, previous);
        select_planet_cells(scene, grid, stages.next("visible cells", costs.select));
    } else {
        select_grid_cells(scene, grid, stages.next("visible cells", costs.select));
        scene.geometry.first_water_cell = scene.geometry.cells.size();
    }

    // 2) The largest tessellation that shows and fits the triangle budget.
    int k = useful_tessellation(s.depth, s.tessellation);
    while (k > 1 && estimate_triangles(scene.geometry.cells, k) > kTriangleBudget) --k;
    scene.geometry.tessellation_used = k;

    // 3) The triangle soup.
    build_mesh(scene, stages.next("mesh", costs.mesh));
    build_cell_blocks(scene);
    progress.report(1.0);
    return scene;
}

std::vector<int> coarse_depths(int depth) {
    std::vector<int> depths;
    if (depth < kCoarseFromDepth) return depths;
    for (int d = depth - 2; d >= kCoarsestDepth; d -= 2) depths.push_back(d);
    return depths;
}

std::vector<std::size_t> CloudMesh::level_columns() const {
    std::vector<std::size_t> columns{across.size()};
    if (coarse) {
        for (const CoarseLevel& level : *coarse) columns.push_back(level.size());
    }
    return columns;
}

Scene reusable_part(const Scene& scene) {
    Scene part;
    part.settings = scene.settings;
    part.models = scene.models;
    // The mesh of the clouds, without the clouds (build_cloud_layer).
    part.cloud_layer.mesh = scene.cloud_layer.mesh;
    return part;
}

double scene_cost(const ViewSettings& settings) { return scene_costs(sanitized(settings)).total(); }

double scene_layers_cost(const ViewSettings& settings) {
    return settings.planet ? 0.45 * thousand_columns(sanitized(settings)) : 0.0;
}

double scene_upload_cost(const ViewSettings& settings) {
    const ViewSettings s = sanitized(settings);
    const double columns = thousand_columns(s);
    return s.planet ? 1.0 * columns : 0.05 * columns * static_cast<double>(std::max<std::uint32_t>(s.num_shells, 1));
}

procgen::CellKind cell_kind(const Scene& scene, std::size_t column, std::uint32_t shell) {
    return scene.planet_cells->kind(column, shell);
}

bool drawn_solid(const ViewSettings& settings, procgen::CellKind kind) {
    if (kind == procgen::CellKind::Sea || kind == procgen::CellKind::SeaIce) return settings.show_water;
    return procgen::info(kind).opaque;
}

bool drawn_as_water(procgen::CellKind kind) {
    using procgen::CellKind;
    return kind == CellKind::Sea || kind == CellKind::SeaIce || kind == CellKind::River || kind == CellKind::Lake;
}

}  // namespace sphorex::viewer
