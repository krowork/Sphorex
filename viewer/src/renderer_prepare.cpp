// The scene as the GPU takes it, worked out on any thread: its vertices,
// the blocks they are culled in, and the corners of the clouds' columns.
// No call of OpenGL here, so it is tested without a window.
#include "renderer.hpp"

#include "renderer_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace sphorex::viewer {

using namespace rendering;

namespace {

using FaceVertex = SceneRenderer::Prepared::FaceVertex;
static_assert(sizeof(FaceVertex) == 24);

std::uint32_t pack_normal(const float* n) {
    std::uint32_t packed = 0;
    for (int k = 0; k < 3; ++k) {
        const auto x = static_cast<std::int32_t>(std::lround(std::clamp(n[k], -1.0f, 1.0f) * 511.0f));
        packed |= (static_cast<std::uint32_t>(x) & 0x3FFu) << (10 * k);
    }
    return packed;
}

/// The triangles are culled in this many blocks, of at least so many each.
constexpr std::size_t kFaceBlocks = 1536;
constexpr std::size_t kMinBlockTriangles = 64;

/// Adds blocks of the vertices [first, end) of `out`, whose positions (xyz)
/// from `first` on are `positions`, to cull them by. `detail`: the detail
/// patch they all lie in (-1: none), which is culled as one block.
void add_face_blocks(PreparedScene& out, std::span<const float> positions, std::size_t first, std::size_t end,
                     int level, bool water, int detail = -1, bool skirt = false) {
    const std::size_t step =
        detail >= 0 ? std::max<std::size_t>(end - first, 1)
                    : 3 * std::max(kMinBlockTriangles, (end - first) / 3 / kFaceBlocks + 1);
    for (std::size_t at = first; at < end; at += step) {
        const std::size_t count = std::min(step, end - at);
        const Patch patch = point_patch(positions.subspan(3 * (at - first), 3 * count));
        out.face_blocks.push_back({patch, {static_cast<int>(at), static_cast<int>(count)}, level, water, detail, skirt});
        out.highest = std::max(out.highest, patch.highest);
    }
}

/// Adds blocks of the vertices of the scene's cells [first, end), of the
/// planet's columns (of depth `depth`), each within one detail patch: the
/// cells are in the order of their columns.
void add_patch_blocks(PreparedScene& out, const SceneGeometry& geometry, std::size_t first, std::size_t end,
                      int depth, bool water) {
    for (std::size_t c = first; c < end;) {
        const std::size_t patch = detail_patch(geometry.cells[c].column, depth);
        std::size_t next = c + 1;
        while (next < end && detail_patch(geometry.cells[next].column, depth) == patch) ++next;
        const std::size_t from = 3 * geometry.cells[c].first_triangle;
        const SceneCell& last = geometry.cells[next - 1];
        const std::size_t to = 3 * (last.first_triangle + last.triangle_count);
        add_face_blocks(out, std::span(geometry.positions).subspan(3 * from, 3 * (to - from)), from, to, 0, water,
                        static_cast<int>(patch));
        c = next;
    }
}

constexpr auto kNone = std::numeric_limits<std::uint32_t>::max();

/// The cells at the top of each of the planet's columns: of its ground and
/// of its water (kNone: none).
struct ColumnTops {
    std::vector<std::uint32_t> ground, water;
};

ColumnTops column_tops(const Scene& scene) {
    const std::size_t columns = scene.cloud_layer.mesh->across.size();
    ColumnTops tops{std::vector<std::uint32_t>(columns, kNone), std::vector<std::uint32_t>(columns, kNone)};
    for (std::size_t i = 0; i < scene.geometry.cells.size(); ++i) {
        const SceneCell& sc = scene.geometry.cells[i];
        std::uint32_t& top = (i >= scene.geometry.first_water_cell ? tops.water : tops.ground)[sc.column];
        if (top == kNone || sc.cell.id.shell() > scene.geometry.cells[top].cell.id.shell()) top = static_cast<std::uint32_t>(i);
    }
    return tops;
}

/// Writes faces of columns into `out`, and their blocks.
class FaceWriter {
public:
    /// `skirts`: what it writes are skirts (Block::skirt).
    explicit FaceWriter(PreparedScene& out, bool skirts = false)
        : out_(out), first_(out.vertices.size()), skirts_(skirts) {}

    /// Wound counter-clockwise seen from where `outward` points, as the planet's faces.
    /// `color`: its index into the colours (FaceVertex::cell).
    void triangle(std::array<std::pair<Vec3, Vec3>, 3> v, const Vec3& outward, std::uint32_t color,
                  double water_shells) {
        if (dot(cross(v[1].first - v[0].first, v[2].first - v[0].first), outward) < 0.0) std::swap(v[1], v[2]);
        for (const auto& [p, n] : v) vertex(p, n, color, water_shells);
    }
    /// A wall along the edge from `u0` to `v0` (any length), from radius
    /// `below` up to `top`, facing out of the column whose edge it is.
    void wall(const Vec3& u0, const Vec3& v0, double below, double top, std::uint32_t color, double water_shells) {
        const Vec3 u = u0.normalized(), v = v0.normalized();
        const Vec3 normal = -cross(u, v).normalized();
        triangle({{{u * below, normal}, {v * below, normal}, {v * top, normal}}}, normal, color, water_shells);
        triangle({{{u * below, normal}, {v * top, normal}, {u * top, normal}}}, normal, color, water_shells);
    }
    /// Makes blocks of the faces written since the last ones.
    void close_blocks(int level, bool water, int detail) {
        add_face_blocks(out_, positions_, first_, out_.vertices.size(), level, water, detail, skirts_);
        first_ = out_.vertices.size();
        positions_.clear();
    }

private:
    void vertex(const Vec3& p, const Vec3& n, std::uint32_t color, double water_shells) {
        const float normal[3] = {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)};
        const float xyz[3] = {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
        out_.vertices.push_back({xyz[0], xyz[1], xyz[2], pack_normal(normal), static_cast<float>(color),
                                 static_cast<float>(water_shells)});
        positions_.insert(positions_.end(), xyz, xyz + 3);
    }

    PreparedScene& out_;
    std::size_t first_ = 0;
    bool skirts_ = false;
    std::vector<float> positions_;  ///< of the vertices from first_ on
};

constexpr double kNoValue = std::numeric_limits<double>::quiet_NaN();

/// What the columns of a level show: the planet's own, or of a coarse level
/// the means of the planet's columns under each (coarse_means()).
struct LevelTops {
    std::vector<double> ground;  ///< radius of the top of the ground (NaN: none)
    std::vector<double> water;   ///< of the water, where it is drawn (NaN: none)
    std::vector<double> water_shells;  ///< SceneCell::water_shells of the water drawn
    /// Into the colours (FaceVertex::cell): the cells', then the means' (kNone: none).
    std::vector<std::uint32_t> ground_color, water_color;
    /// For the level after: the mean ground before it stands on the shells,
    /// the mean water of all the columns that have any, the share of the
    /// columns that have it and the mean of their shells.
    std::vector<double> ground_mean, any_water, water_share, any_shells;
};

/// The tops of the planet's columns (as ColumnTops) and of each coarse
/// level's (LevelTops), finest first, and in `means` the colours of the
/// coarse levels. A coarse column has water where at least half of the
/// planet's columns under it do, over its ground. Its heights stand on the
/// boundaries of its shells, grouped as the width of its cells lets them be
/// (shell_stride()).
std::vector<LevelTops> level_tops(const Scene& scene, const std::vector<CoarseLevel>& levels, const ColumnTops& tops,
                                  ColorMeans& means) {
    const auto cells = static_cast<std::uint32_t>(scene.geometry.cells.size());
    std::vector<LevelTops> all(levels.size() + 1);
    LevelTops& fine = all[0];
    const std::size_t columns = tops.ground.size();
    for (std::size_t c = 0; c < columns; ++c) {
        const std::uint32_t ground = tops.ground[c], water = tops.water[c];
        fine.ground.push_back(ground == kNone ? kNoValue : scene.geometry.cells[ground].cell.r_outer);
        fine.water.push_back(water == kNone ? kNoValue : scene.geometry.cells[water].cell.r_outer);
        fine.water_shells.push_back(water == kNone ? kNoValue : scene.geometry.cells[water].water_shells);
        fine.water_share.push_back(water == kNone ? 0.0 : 1.0);
    }
    fine.ground_mean = fine.ground;
    fine.ground_color = tops.ground;
    fine.water_color = tops.water;
    fine.any_water = fine.water;
    fine.any_shells = fine.water_shells;
    means = {};
    means.first.push_back(0);
    const RadialLayers& layers = scene.models.planet->grid().layers();
    int shift = 0;
    for (std::size_t l = 0; l < levels.size(); ++l) {
        const LevelTops& finer = all[l];
        LevelTops& here = all[l + 1];
        const int step = levels[l].shift - shift;
        shift = levels[l].shift;
        here.ground_mean = coarse_means(finer.ground_mean, step);
        here.any_water = coarse_means(finer.any_water, step);
        here.water_share = coarse_means(finer.water_share, step);
        here.any_shells = coarse_means(finer.any_shells, step);
        const std::size_t count = here.ground_mean.size();
        // As wide as a square of their area.
        const double cell = std::sqrt(4.0 * kPi / static_cast<double>(count)) * layers.r_max();
        const std::uint32_t stride = shell_stride(layers, cell);
        for (const double r : here.ground_mean) here.ground.push_back(nearest_boundary(layers, r, stride));
        here.water.assign(count, kNoValue);
        here.water_shells.assign(count, kNoValue);
        // The mean of the colours of the columns under each that have one.
        auto mean_color = [&](const std::vector<std::uint32_t>& colors, std::size_t j) {
            const std::size_t first = means.parts.size();
            const std::size_t run = std::size_t{1} << step;
            for (std::size_t c = j * run; c < (j + 1) * run; ++c) {
                if (colors[c] != kNone) means.parts.push_back(colors[c]);
            }
            if (means.parts.size() == first) return kNone;
            means.first.push_back(static_cast<std::uint32_t>(means.parts.size()));
            return cells + static_cast<std::uint32_t>(means.size() - 1);
        };
        for (std::size_t j = 0; j < count; ++j) {
            here.ground_color.push_back(mean_color(finer.ground_color, j));
            here.water_color.push_back(mean_color(finer.water_color, j));
            const bool water = here.water_share[j] >= 0.5 && !std::isnan(here.any_water[j]) &&
                               here.water_color[j] != kNone &&
                               (std::isnan(here.ground[j]) ||
                                nearest_boundary(layers, here.any_water[j], stride) > here.ground[j]);
            if (water) {
                here.water[j] = nearest_boundary(layers, here.any_water[j], stride);
                here.water_shells[j] = here.any_shells[j];
            }
        }
    }
    return all;
}

double or_zero(double x) { return std::isnan(x) ? 0.0 : x; }

/// Adds the faces of the coarse levels to `out`, with their blocks, each
/// within one detail patch: of each column, the top of its ground and of its
/// water (LevelTops), each with the walls down to its neighbours' ones
/// where they are lower.
void add_coarse_faces(const std::vector<CoarseLevel>& levels, const std::vector<LevelTops>& tops,
                      PreparedScene& out) {
    FaceWriter writer(out);
    for (std::size_t l = 0; l < levels.size(); ++l) {
        const CoarseLevel& level = levels[l];
        const LevelTops& here = tops[l + 1];
        for (const bool is_water : {false, true}) {
            std::size_t patch = 0;
            for (std::size_t j = 0; j < level.size(); ++j) {
                if (const std::size_t p = detail_patch(j, level.depth); p != patch) {
                    writer.close_blocks(static_cast<int>(l + 1), is_water, static_cast<int>(patch));
                    patch = p;
                }
                const double top = (is_water ? here.water : here.ground)[j];
                if (std::isnan(top)) continue;
                const std::uint32_t color = (is_water ? here.water_color : here.ground_color)[j];
                const double water_shells = is_water ? here.water_shells[j] : 0.0;
                const SphericalTri& t = level.tris[j];
                const Vec3 a = t.a.normalized(), b = t.b.normalized(), c = t.c.normalized();
                writer.triangle({{{a * top, a}, {b * top, b}, {c * top, c}}}, t.vertex_centroid(), color, water_shells);
                for (int e = 0; e < 3; ++e) {
                    const std::size_t n = level.across[j][static_cast<std::size_t>(e)];
                    const double ground = or_zero(here.ground[n]);
                    const double below = is_water ? std::max(ground, or_zero(here.water[n])) : ground;
                    if (below >= top) continue;
                    const auto [u, v] = t.edge(e);
                    writer.wall(u, v, below, top, color, water_shells);
                }
            }
            writer.close_blocks(static_cast<int>(l + 1), is_water, static_cast<int>(patch));
        }
    }
}

/// Adds walls ("skirts") under the edges between detail patches, of the
/// ground of every column of the planet and of each coarse level: from the
/// top of its ground down to the lowest top of the ground within the
/// coarsest level's column across, at any level. Next to a patch drawn at another level
/// the ground across has other heights, which this level's walls may not
/// reach down to; where it is not that low, they are hidden in it. They are
/// drawn only there (Block::skirt).
void add_skirts(const Scene& scene, const std::vector<CoarseLevel>& levels, const std::vector<LevelTops>& tops,
                PreparedScene& out) {
    if (levels.empty()) return;
    const CoarseLevel& coarsest = levels.back();
    const CloudMesh& mesh = *scene.cloud_layer.mesh;
    const auto& columns = scene.models.planet->columns();
    std::vector<double> lowest(coarsest.size(), std::numeric_limits<double>::max());
    // Of every level: those of a coarse one stand on its shells, maybe under its columns'.
    for (std::size_t l = 0; l <= levels.size(); ++l) {
        const int shift = l == 0 ? 0 : levels[l - 1].shift;
        for (std::size_t j = 0; j < tops[l].ground.size(); ++j) {
            double& low = lowest[(j << shift) >> coarsest.shift];
            low = std::min(low, or_zero(tops[l].ground[j]));
        }
    }
    FaceWriter writer(out, true);
    for (std::size_t l = 0; l <= levels.size(); ++l) {
        const CoarseLevel* level = l == 0 ? nullptr : &levels[l - 1];
        const int depth = level ? level->depth : mesh.depth;
        const int shift = level ? level->shift : 0;
        const std::size_t count = level ? level->size() : columns.size();
        std::size_t patch = 0;
        for (std::size_t j = 0; j < count; ++j) {
            if (const std::size_t p = detail_patch(j, depth); p != patch) {
                writer.close_blocks(static_cast<int>(l), false, static_cast<int>(patch));
                patch = p;
            }
            const double top = tops[l].ground[j];
            if (std::isnan(top)) continue;
            const SphericalTri& t = level ? level->tris[j] : columns[j].surface.tri;
            const std::array<std::uint32_t, 3>& across = level ? level->across[j] : mesh.across[j];
            for (int e = 0; e < 3; ++e) {
                const std::size_t n = across[static_cast<std::size_t>(e)];
                if (detail_patch(n, depth) == patch) continue;
                const double below = std::max(lowest[(n << shift) >> coarsest.shift], out.opaque_radius);
                if (below >= top) continue;
                const auto [u, v] = t.edge(e);
                writer.wall(u, v, below, top, tops[l].ground_color[j], 0.0);
            }
        }
        writer.close_blocks(static_cast<int>(l), false, static_cast<int>(patch));
    }
}

}  // namespace

SceneRenderer::Prepared SceneRenderer::prepare(const Scene& scene) {
    Prepared out;
    out.opaque_radius = opaque_radius(scene);
    const CloudLayer& layer = scene.cloud_layer;
    // Only a planet has the mesh of the clouds' columns, and their levels:
    // the plain grid has neither.
    const std::vector<CoarseLevel> no_levels;
    const std::vector<CoarseLevel>& levels = layer.mesh && layer.mesh->coarse ? *layer.mesh->coarse : no_levels;
    const std::vector<std::size_t> level_columns = layer.mesh ? layer.mesh->level_columns() : std::vector<std::size_t>{};
    // As large as a square of their area.
    for (const std::size_t count : level_columns) {
        if (count > 0) out.level_cell_angles.push_back(std::sqrt(4.0 * kPi / static_cast<double>(count)));
    }
    if (!scene.geometry.positions.empty()) {
        std::vector<FaceVertex>& vertices = out.vertices;
        vertices.reserve(scene.geometry.triangle_count() * 3);
        for (std::size_t c = 0; c < scene.geometry.cells.size(); ++c) {
            const SceneCell& cell = scene.geometry.cells[c];
            const std::size_t first = 3 * cell.first_triangle;
            for (std::size_t v = first; v < first + 3 * cell.triangle_count; ++v) {
                const float* p = &scene.geometry.positions[3 * v];
                vertices.push_back({p[0], p[1], p[2], pack_normal(&scene.geometry.normals[3 * v]), static_cast<float>(c),
                                    static_cast<float>(cell.water_shells)});
            }
        }
        // No block has both opaque faces and water.
        const SceneGeometry& geometry = scene.geometry;
        if (levels.empty()) {
            const std::size_t water = geometry.first_water_cell < geometry.cells.size()
                                          ? 3 * geometry.cells[geometry.first_water_cell].first_triangle
                                          : vertices.size();
            add_face_blocks(out, geometry.positions, 0, water, 0, false);
            add_face_blocks(out, std::span(geometry.positions).subspan(3 * water), water, vertices.size(), 0, true);
        } else {
            // Each patch may be drawn at a level of its own.
            add_patch_blocks(out, geometry, 0, geometry.first_water_cell, layer.mesh->depth, false);
            add_patch_blocks(out, geometry, geometry.first_water_cell, geometry.cells.size(), layer.mesh->depth, true);
        }
        // Their caps are flat, as the planet's faces are with one segment per edge.
        if (scene.models.planet && geometry.tessellation_used == 1 && !levels.empty()) {
            const std::vector<LevelTops> tops = level_tops(scene, levels, column_tops(scene), out.color_means);
            add_coarse_faces(levels, tops, out);
            add_skirts(scene, levels, tops, out);
        }
    }
    if (scene.models.planet) {
        const auto& columns = scene.models.planet->columns();
        std::size_t all_columns = 0;
        for (const std::size_t count : level_columns) all_columns += count;
        out.corner_rows = rows(all_columns, kColumnsPerRow);
        std::vector<float>& texels = out.corner_texels;  // rgba; GPUs pad rgb
        texels.reserve(static_cast<std::size_t>(out.corner_rows) * kColumnsPerRow * 12);
        auto add_corners = [&](const SphericalTri& t) {
            for (const Vec3& corner : {t.a.normalized(), t.b.normalized(), t.c.normalized()}) {
                for (const double x : {corner.x, corner.y, corner.z, 0.0}) texels.push_back(static_cast<float>(x));
            }
        };
        for (const terrain::Column& column : columns) add_corners(column.surface.tri);
        for (const CoarseLevel& level : levels) {
            for (const SphericalTri& t : level.tris) add_corners(t);
        }
        const std::size_t used = texels.size();
        texels.resize(static_cast<std::size_t>(out.corner_rows) * kColumnsPerRow * 12);
        const RadialLayers& layers = scene.models.planet->grid().layers();
        for (std::uint32_t s = 0; s <= layers.num_shells(); ++s) out.radii.push_back(static_cast<float>(layers.boundary(s)));

        // The cones of the blocks of each level, whose columns follow each other.
        std::vector<float> corners;
        std::size_t first_column = 0;
        for (const std::size_t count : level_columns) {
            out.cloud_level_blocks.push_back(out.cones.size());
            const std::size_t block_columns = cloud_block_columns(count);
            for (std::size_t first = 0; first < count; first += block_columns) {
                corners.clear();
                for (std::size_t c = first_column + first; c < first_column + std::min(first + block_columns, count); ++c) {
                    for (std::size_t i = 0; i < 12; ++i) {
                        if (i % 4 != 3 && 12 * c + i < used) corners.push_back(texels[12 * c + i]);
                    }
                }
                const Patch patch = point_patch(corners);
                out.cones.push_back({patch.direction, patch.angle});
            }
            first_column += count;
        }
        out.cloud_level_blocks.push_back(out.cones.size());
        // The planet's blocks of clouds are its detail patches, whose level
        // is that of its faces: from the lowest ground to the highest face.
        if (!levels.empty() && out.cloud_level_blocks[1] == kDetailPatches) {
            const double top = out.highest > 0.0 ? out.highest : out.radii.back();
            for (std::size_t b = 0; b < kDetailPatches; ++b) {
                out.detail_patches.push_back(
                    cone_patch(out.cones[b].direction, out.cones[b].angle, out.opaque_radius, top));
            }
        }
    }
    return out;
}

}  // namespace sphorex::viewer
