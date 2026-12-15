// The renderer: what its passes share, the scene as the GPU takes it, and
// the calls of SceneRenderer, each handed to its pass.
#include "renderer.hpp"

#include "renderer_internal.hpp"
#include "shaders.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace sphorex::viewer::rendering {

SkyColors sky_over(const Vec3& eye, const Lighting& lighting, const Atmosphere& atmosphere) {
    const Vec3 up = eye.normalized();
    SkyColors sky = lighting.mode == Lighting::Mode::DailyMean
                        ? daily_mean_sky_colors(up.z, lighting.star_direction.z, lighting.flux_scale)
                        : sky_colors(dot(up, lighting.star_direction) + atmosphere.horizon_dip(eye.length()),
                                     lighting.air_look);
    if (lighting.mode == Lighting::Mode::Star) {  // in the moon's shadow the sky darkens too
        sky.zenith = sky.zenith * lighting.starlight;
        sky.horizon = sky.horizon * lighting.starlight;
        sky.glow = sky.glow * lighting.starlight;
    }
    return sky;
}

void Buffer::release() {
    if (array != 0) rlUnloadVertexArray(array);
    if (buffer != 0) rlUnloadVertexBuffer(buffer);
    array = buffer = 0;
    capacity = 0;
}

void Program::load(const char* vertex_code, const char* fragment_code) {
    shader = LoadShaderFromMemory(vertex_code, fragment_code);
}

void Program::use() const { rlEnableShader(shader.id); }

void Program::set(int location, int value) const { SetShaderValue(shader, location, &value, SHADER_UNIFORM_INT); }

void Program::set(int location, float value) const {
    SetShaderValue(shader, location, &value, SHADER_UNIFORM_FLOAT);
}

void Program::set(int location, const Vec3& value) const {
    const float v[3] = {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
    SetShaderValue(shader, location, v, SHADER_UNIFORM_VEC3);
}

void Program::set(int location, const Vector3& value) const {
    SetShaderValue(shader, location, &value, SHADER_UNIFORM_VEC3);
}

void Program::set(int location, const Vector4& value) const {
    SetShaderValue(shader, location, &value, SHADER_UNIFORM_VEC4);
}

void Program::set(int location, std::span<const Vec3> values) const {
    std::vector<float> v;
    v.reserve(3 * values.size());
    for (const Vec3& x : values) {
        for (const double c : {x.x, x.y, x.z}) v.push_back(static_cast<float>(c));
    }
    SetShaderValueV(shader, location, v.data(), SHADER_UNIFORM_VEC3, static_cast<int>(values.size()));
}

void LitProgram::load(const char* vertex_code, const char* fragment_code) {
    Program::load(vertex_code, fragment_code);
    view_pos_ = location("viewPos");
    sun_dir_ = location("sunDir");
    light_mode_ = location("lightMode");
    flux_scale_ = location("fluxScale");
    air_ = location("air");
    sky_zenith_ = location("skyZenith");
    sky_horizon_ = location("skyHorizon");
    sky_glow_ = location("skyGlow");
    horizon_dip_ = location("horizonDip");
    skylight_ = location("skylightStrength");
    air_shell_ = location("airShell");
    moon_ball_ = location("moonBall");
    star_angle_ = location("starAngle");
}

void LitProgram::set_lighting(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere) const {
    set(view_pos_, camera.position);
    set(light_mode_, static_cast<int>(lighting.mode));
    set(sun_dir_, lighting.star_direction);
    set(flux_scale_, lighting.flux_scale);
    const Lighting::MoonLook& moon = lighting.moon;
    const bool moon_shown = lighting.mode == Lighting::Mode::Star && moon.radius > 0.0;
    set(moon_ball_, Vector4{static_cast<float>(moon.centre.x), static_cast<float>(moon.centre.y),
                            static_cast<float>(moon.centre.z), moon_shown ? static_cast<float>(moon.radius) : 0.0f});
    set(star_angle_, lighting.star_angle);

    set(air_, lighting.air);
    if (lighting.air <= 0.0) return;
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    set(horizon_dip_, atmosphere.horizon_dip(eye.length()));
    set(skylight_, lighting.air_look.skylight);
    const SkyColors sky = sky_over(eye, lighting, atmosphere);
    set(sky_zenith_, sky.zenith);
    set(sky_horizon_, sky.horizon);
    set(sky_glow_, sky.glow);
    set(air_shell_, Vec3{atmosphere.floor, atmosphere.thickness, atmosphere.extinction});
}

std::string lit_prelude() { return std::string("#version 330\n") + shaders::light_glsl; }

std::string define(const char* name, double value) {
    return std::string("#define ") + name + " " + std::to_string(value) + "\n";
}

View view(const Camera3D& camera, double opaque_radius) {
    const float16 clip = MatrixToFloatV(world_to_clip());
    // Also from among the cells, as on the surface: the ball lies under every
    // face, so the ground hides what is behind it from any eye above it (and
    // View::sees() hides nothing from an eye within it).
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    return View(eye, clip.v, opaque_radius);
}

}  // namespace sphorex::viewer::rendering

namespace sphorex::viewer {

using namespace rendering;

namespace {

using FaceVertex = SceneRenderer::Prepared::FaceVertex;
static_assert(sizeof(FaceVertex) == 24);

/// The triangles are culled in this many blocks, of at least so many each.
constexpr std::size_t kFaceBlocks = 1536;
constexpr std::size_t kMinBlockTriangles = 64;

}  // namespace

SceneRenderer::SceneRenderer() = default;

SceneRenderer::~SceneRenderer() = default;

namespace {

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
/// coarsest level's column across, at any level (without coarse levels:
/// down to the opaque ball, under any finer cells too). Next to a patch drawn
/// at another level or refined the ground across has other heights, which
/// this level's walls may not reach down to; where it is not that low, they
/// are hidden in it. They are drawn only there (Block::skirt).
void add_skirts(const Scene& scene, const std::vector<CoarseLevel>& levels, const std::vector<LevelTops>& tops,
                PreparedScene& out) {
    const CloudMesh& mesh = *scene.cloud_layer.mesh;
    const auto& columns = scene.models.planet->columns();
    const int coarsest_shift = levels.empty() ? 0 : levels.back().shift;
    std::vector<double> lowest(columns.size() >> coarsest_shift, levels.empty() ? 0.0 : std::numeric_limits<double>::max());
    // Of every level: those of a coarse one stand on its shells, maybe under its columns'.
    for (std::size_t l = 0; !levels.empty() && l <= levels.size(); ++l) {
        const int shift = l == 0 ? 0 : levels[l - 1].shift;
        for (std::size_t j = 0; j < tops[l].ground.size(); ++j) {
            double& low = lowest[(j << shift) >> coarsest_shift];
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
                const double below = std::max(lowest[(n << shift) >> coarsest_shift], out.opaque_radius);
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
    out.refine = RefineSource::of(scene, out.opaque_radius);
    const CloudLayer& layer = scene.cloud_layer;
    const std::vector<CoarseLevel> no_levels;
    const std::vector<CoarseLevel>& levels = layer.mesh->coarse ? *layer.mesh->coarse : no_levels;
    // As large as a square of their area.
    for (const std::size_t count : layer.mesh->level_columns()) {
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
        if (levels.empty() && !out.refine) {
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
        } else if (out.refine) {
            // Only next to the refined patches.
            add_skirts(scene, {}, level_tops(scene, {}, column_tops(scene), out.color_means), out);
        }
    }
    if (scene.models.planet) {
        const auto& columns = scene.models.planet->columns();
        std::size_t all_columns = 0;
        for (const std::size_t count : layer.mesh->level_columns()) all_columns += count;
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
        for (const std::size_t count : layer.mesh->level_columns()) {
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
        const double top = out.highest > 0.0 ? out.highest : out.radii.back();
        if (!levels.empty() && out.cloud_level_blocks[1] == kDetailPatches) {
            for (std::size_t b = 0; b < kDetailPatches; ++b) {
                out.detail_patches.push_back(
                    cone_patch(out.cones[b].direction, out.cones[b].angle, out.opaque_radius, top));
            }
        } else if (out.refine) {
            for (const SurfaceCell& patch : surface_cells(kDetailPatchDepth)) {
                std::vector<float> points;
                for (const Vec3& corner : {patch.tri.a, patch.tri.b, patch.tri.c}) {
                    for (const double x : {corner.x, corner.y, corner.z}) points.push_back(static_cast<float>(x));
                }
                const Patch cone = point_patch(points);
                out.detail_patches.push_back(cone_patch(cone.direction, cone.angle, out.opaque_radius, top));
            }
        }
    }
    return out;
}

void SceneRenderer::upload(const Scene& scene) { upload(scene, prepare(scene)); }

void SceneRenderer::upload(const Scene& scene, Prepared prepared) {
    level_cell_angles_ = prepared.level_cell_angles;
    detail_patches_ = prepared.detail_patches;
    if (!detail_patches_.empty() && patch_neighbors_.empty()) {
        const SurfaceTiling patches(kDetailPatchDepth);
        for (std::size_t p = 0; p < patches.size(); ++p) patch_neighbors_.push_back(patches.neighbors(p));
    }
    faces_.upload(scene, prepared);
    clouds_.upload_columns(prepared);
}

void SceneRenderer::update_colors(const Scene& scene) { faces_.update_colors(scene); }

void SceneRenderer::cast_shadows(const Vec3& eye, double eye_height, const Vec3& star_direction, bool clouds,
                                 double fade) {
    shadows_.cast(eye, eye_height, star_direction, clouds, fade, faces_, clouds_);
}

bool SceneRenderer::load_stars(const char* path) { return sky_.load_stars(path); }

void SceneRenderer::draw_sky(const Camera3D& camera, const Lighting& lighting) const {
    sky_.draw_sky(camera, lighting, atmosphere(lighting));
}

double SceneRenderer::stars_seen(const Camera3D& camera, const Lighting& lighting) const {
    return sky_.stars_seen(camera, lighting, atmosphere(lighting));
}

void SceneRenderer::draw_moon(const Camera3D& camera, const Lighting& lighting) const {
    sky_.draw_moon(camera, lighting, atmosphere(lighting));
}

void SceneRenderer::draw_faces(const Camera3D& camera, const Lighting& lighting, bool colors) {
    if (faces_.empty()) return;
    // Only the depths: as they were drawn (for the clouds to hide behind).
    if (!colors && Vector3Equals(camera.position, drawn_from_)) {
        faces_.draw(camera, lighting, atmosphere(lighting), view(camera), outside(camera), colors, shadows_,
                    drawn_levels_);
        return;
    }
    PatchLevels levels = detail(camera, lighting);
    // Those wanted finer, as they are built.
    if (!levels.refined.empty() || faces_.refine_most() > 0) {
        levels.refined = faces_.refine(levels.refined);
        levels.find_uneven(patch_neighbors_);
    }
    faces_.draw(camera, lighting, atmosphere(lighting), view(camera), outside(camera), colors, shadows_, levels);
    if (colors) {
        drawn_levels_ = std::move(levels);
        drawn_from_ = camera.position;
    }
}

void SceneRenderer::upload_edges(const SceneEdges& edges) { edges_.upload(edges); }

void SceneRenderer::draw_edges(const Camera3D& camera, Color color, bool faces, const Lighting& lighting) {
    edges_.draw(camera, color, faces, lighting, atmosphere(lighting), view(camera));
}

void SceneRenderer::upload_clouds(const CloudLayer& layer) { clouds_.upload(layer); }

void SceneRenderer::finish_clouds() { clouds_.finish(); }

void SceneRenderer::draw_clouds(const Camera3D& camera, const Lighting& lighting, bool clouds, bool rain,
                                double fade, double streak_seconds, double density, double surface) {
    clouds_.draw(camera, lighting, atmosphere(lighting), view(camera), clouds, rain, fade, streak_seconds, density,
                 surface, detail(camera, lighting, false).level);
}

bool SceneRenderer::load_streaks(const char* rain_path, const char* snow_path) {
    return clouds_.load_streaks(rain_path, snow_path);
}

Atmosphere SceneRenderer::atmosphere(const Lighting& lighting) const {
    return Atmosphere::over(faces_.opaque_radius(), faces_.highest(), lighting.air_look.haze);
}

View SceneRenderer::view(const Camera3D& camera) const { return rendering::view(camera, faces_.opaque_radius()); }

bool SceneRenderer::outside(const Camera3D& camera) const {
    // The nearest are clipped, which would open the cells right before the camera.
    return Vector3Length(camera.position) > faces_.highest() + 2.0 * rlGetCullDistanceNear();
}

PatchLevels SceneRenderer::detail(const Camera3D& camera, const Lighting& lighting, bool refine) const {
    PatchLevels levels;
    const bool coarse = level_cell_angles_.size() >= 2;
    const int most = refine ? faces_.refine_most() : 0;
    if (detail_patches_.empty() || (!coarse && most == 0) || camera.projection != CAMERA_PERSPECTIVE) return levels;
    const double radius = faces_.highest();
    const double pixels = pixels_per_radian(camera.fovy * DEG2RAD, GetRenderHeight());
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    const Atmosphere air = atmosphere(lighting);
    const View in_sight = view(camera);
    const double step = faces_.shell();
    levels.level.reserve(detail_patches_.size());
    std::vector<double> distances;
    // Beyond this, a step of the ground looks smaller than kDetailPixels: no refining.
    const double steps_show = step * pixels / kDetailPixels;
    for (const Patch& patch : detail_patches_) {
        // Without coarse levels, only those near enough are worked out.
        if (!coarse && (patch.center - eye).length() - patch.radius > steps_show) {
            levels.level.push_back(0);
            levels.refined.push_back(0);
            distances.push_back(steps_show);
            continue;
        }
        const Vec3 nearest = nearest_point(eye, patch);
        const double distance = (nearest - eye).length();
        // Refined only in sight, where its steps would show even in clear air.
        const bool finer = most > 0 && in_sight.sees(patch) &&
                           refine_depths(level_cell_angles_[0], step, radius, distance, pixels, kDetailPixels, most) > 0;
        // What the air lets through on the way there, as the faces' shader
        // dims them (light.glsl, through_air()), least in the colour that
        // it dims least; from its top, through the thinnest air.
        double seen = 1.0;
        if ((coarse || finer) && lighting.air > 0.0 && nearest.length() > 0.0) {
            seen = std::exp(-lighting.air * kLeastAirColor * air.depth(eye, nearest.normalized() * patch.highest));
        }
        levels.level.push_back(coarse ? detail_level(level_cell_angles_, radius, distance, pixels, detail_pixels(seen)) : 0);
        if (most > 0) {
            levels.refined.push_back(
                finer ? refine_depths(level_cell_angles_[0], step, radius, distance, pixels, detail_pixels(seen), most)
                      : 0);
            distances.push_back(distance);
        }
    }
    if (most > 0) limit_refinement(levels.refined, distances, faces_.patch_cells(), kRefinedCells);
    levels.find_uneven(patch_neighbors_);
    return levels;
}

void draw_segments(const std::vector<Vec3>& points, Color color) {
    // rlVertex3f flushes the batch by itself when it fills up.
    rlBegin(RL_LINES);
    rlColor4ub(color.r, color.g, color.b, color.a);
    for (std::size_t i = 0; i + 1 < points.size(); i += 2) {
        rlVertex3f(static_cast<float>(points[i].x), static_cast<float>(points[i].y),
                   static_cast<float>(points[i].z));
        rlVertex3f(static_cast<float>(points[i + 1].x), static_cast<float>(points[i + 1].y),
                   static_cast<float>(points[i + 1].z));
    }
    rlEnd();
}

}  // namespace sphorex::viewer
