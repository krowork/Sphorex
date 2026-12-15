// Sphorex Viewer — the parts of SceneRenderer (renderer.hpp), each with its
// own programs, uniforms and buffers: the faces of the cells, their edges, the
// clouds and the rain, the shadows and the sky. SceneRenderer owns one of
// each and calls them in their order; they are not used elsewhere.
#pragma once

#include "atmosphere.hpp"
#include "culling.hpp"
#include "refine.hpp"
#include "scene.hpp"
#include "scene_pick.hpp"
#include "shadows.hpp"

#include <raylib.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace sphorex::viewer {

struct Lighting;  // renderer.hpp

namespace rendering {

/// Consecutive vertices or instances that are drawn together, or not at all.
struct Range {
    int first = 0;
    int count = 0;
};

/// Vertices drawn together, and what holds them, to cull them at once.
struct Block {
    Patch patch;
    Range vertices;
    int level = 0;  ///< of detail: 0 = the planet's cells, else coarse level `level` - 1
    bool water = false;
    int detail = -1;  ///< the detail patch it lies in (detail_patch()); -1: none, always at level 0
    /// Walls under the edges of its patch, drawn only where it borders one
    /// at another level (PatchLevels::uneven).
    bool skirt = false;
};

/// Colours that are means of others: those of the faces of the coarse
/// levels, which come after the cells' (Scene::colors) as the faces take
/// them (FaceVertex::cell). Each is the mean of some of the cells' colours or
/// of the means before it, as their indices into both.
struct ColorMeans {
    std::vector<std::uint32_t> first;  ///< of the parts of each mean, and the end of the last
    std::vector<std::uint32_t> parts;

    [[nodiscard]] std::size_t size() const { return first.empty() ? 0 : first.size() - 1; }
    /// The means, of the cells' colours `cells`.
    [[nodiscard]] std::vector<Rgba> of(std::span<const Rgba> cells) const;
};

/// The level of detail of each detail patch (none: level 0 everywhere), the
/// depths finer than the planet's it is drawn with (none: 0 everywhere; see
/// refine.hpp), and whether it borders a patch drawn otherwise.
struct PatchLevels {
    std::vector<int> level;
    std::vector<int> refined;
    std::vector<std::uint8_t> uneven;

    /// Sets `uneven` from the others, with the patches across the edges of each.
    void find_uneven(std::span<const std::array<std::uint32_t, 3>> neighbors);
};

/// Whether a block of this level and detail patch (as Block's) is drawn,
/// given the level of each patch (empty: level 0 everywhere), of which the
/// pass has only the first `levels` ones.
[[nodiscard]] inline bool drawn_at(int level, int detail, std::span<const int> patch_levels, int levels) {
    const int wanted = detail < 0 || patch_levels.empty()
                           ? 0
                           : std::clamp(patch_levels[static_cast<std::size_t>(detail)], 0, std::max(0, levels - 1));
    return level == wanted;
}

/// The cone from the origin that holds a block of the planet's columns.
struct Cone {
    Vec3 direction;
    double angle = 0.0;
};

/// Vertices or instances on the GPU.
struct Buffer {
    unsigned int array = 0;  ///< vertex array (0: none)
    unsigned int buffer = 0;
    std::size_t capacity = 0;  ///< bytes of the buffer, of those that are refilled

    void release();
};

/// What SceneRenderer::upload() sends of a scene, worked out from it on any
/// thread (SceneRenderer::prepare()): that takes longer than to send it.
struct PreparedScene {
    /// Vertex of the cells' triangles, as shaders/faces.vert takes it.
    struct FaceVertex {
        float x, y, z;
        std::uint32_t normal;  ///< 10 bits per coordinate (GL_INT_2_10_10_10_REV)
        /// Index of its cell (a float, as raylib's attributes: exact up to 2^24)
        /// and its SceneCell::water_shells.
        float cell;
        float water_shells;
    };

    std::vector<FaceVertex> vertices;
    /// The opaque ones, then the water's, of the planet's cells and then of
    /// each coarse level that has its faces.
    std::vector<Block> face_blocks;
    /// Angular size (rad) of the cells of each level of detail: the
    /// planet's, then each coarse level's (CloudLayer::coarse).
    std::vector<double> level_cell_angles;
    double highest = 0.0;
    double opaque_radius = 0.0;
    /// Of the planet's columns (none without a planet): the texels of the
    /// corner texture, in its rows, the shells' boundaries and the cones.
    std::vector<float> corner_texels;
    int corner_rows = 0;
    std::vector<float> radii;
    /// Of each block of the clouds' faces: those of the planet's columns,
    /// then those of each coarse level's (CloudLayer::level_columns()).
    std::vector<Cone> cones;
    /// The first block of each level, and the end of the last.
    std::vector<std::size_t> cloud_level_blocks;
    /// The colours of the faces of the coarse levels.
    ColorMeans color_means;
    /// Bounds of each detail patch, when the planet has coarse levels or may
    /// be refined (else none: one level for all).
    std::vector<Patch> detail_patches;
    /// What its patches are refined from (null: they are not).
    std::shared_ptr<const RefineSource> refine;
};

/// A shading program, whose uniforms are set from their C++ types. Each
/// set() makes it the program in use, as raylib's SetShaderValue() does.
struct Program {
    Shader shader{};

    void load(const char* vertex_code, const char* fragment_code);
    void unload() const { UnloadShader(shader); }
    [[nodiscard]] int location(const char* name) const { return GetShaderLocation(shader, name); }
    [[nodiscard]] int mvp() const { return shader.locs[SHADER_LOC_MATRIX_MVP]; }
    void use() const;

    void set(int location, int value) const;
    void set(int location, float value) const;
    void set(int location, double value) const { set(location, static_cast<float>(value)); }
    void set(int location, const Vec3& value) const;
    void set(int location, const Vector3& value) const;
    void set(int location, const Vector4& value) const;
    /// A vec3 array.
    void set(int location, std::span<const Vec3> values) const;
    /// Where a sampler of this name looks (a texture slot).
    void set_sampler(const char* name, int slot) const { set(location(name), slot); }
};

/// A program with the lights and the air of Lighting (shaders/light.glsl).
class LitProgram : public Program {
public:
    void load(const char* vertex_code, const char* fragment_code);
    /// Sets them for a frame seen from this camera.
    void set_lighting(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere) const;

private:
    int view_pos_ = -1;
    int sun_dir_ = -1;
    int light_mode_ = -1;
    int flux_scale_ = -1;
    int air_ = -1;
    int sky_zenith_ = -1;
    int sky_horizon_ = -1;
    int sky_glow_ = -1;
    int horizon_dip_ = -1;
    int air_shell_ = -1;
    int skylight_ = -1;
    int moon_ball_ = -1;
    int star_angle_ = -1;
};

/// The code that every lit program starts with (light.glsl), and a #define line.
[[nodiscard]] std::string lit_prelude();
[[nodiscard]] std::string define(const char* name, double value);

/// What the camera sees past the planet, for the frame being drawn.
[[nodiscard]] View view(const Camera3D& camera, double opaque_radius);

class ShadowPass;

/// The faces of the cells: opaque, then the water over them, see-through,
/// coloured from a texture of the cells' colours.
class FacePass {
public:
    /// A detail patch with finer cells (refine_patch()).
    struct Refined {
        int extra = 0;
        std::vector<PreparedScene::FaceVertex> vertices;  ///< until they are sent to the GPU
        Buffer faces;                                      ///< there
        int first_water = 0, count = 0;                    ///< of its vertices
        Patch opaque, water;  ///< bounds of each part
        unsigned long long used = 0;  ///< the last frame it was wanted in
    };

    FacePass();
    ~FacePass();
    FacePass(const FacePass&) = delete;
    FacePass& operator=(const FacePass&) = delete;

    /// Replaces the faces and their colours.
    void upload(const Scene& scene, PreparedScene& prepared);
    /// Replaces only the colours (of the cells last uploaded).
    void update_colors(const Scene& scene);
    /// `outside`: the camera is out of all the cells. `colors`: false to draw
    /// only their depths. `levels`: of detail of each detail patch (Block::level),
    /// or the finest there is under it.
    /// there is under it.
    void draw(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere, const View& seen,
              bool outside, bool colors, const ShadowPass& shadows, const PatchLevels& levels = {}) const;
    /// The depths of the opaque faces in a shadow box, with the program in use.
    void draw_shadow_casters(const ShadowBox& box) const;

    [[nodiscard]] bool empty() const { return faces_.array == 0; }
    /// Takes the refined patches built since, starts building more of those
    /// `wanted` (the depths finer than the planet's of each detail patch), and
    /// gives those it draws now (PatchLevels::refined): each the depths it
    /// was built with, or 0 while it is not.
    [[nodiscard]] std::vector<int> refine(std::span<const int> wanted);
    /// The most depths that a patch may be refined by (0: none), and the
    /// planet's cells in each.
    [[nodiscard]] int refine_most() const;
    [[nodiscard]] std::size_t patch_cells() const;
    /// The mean thickness of the planet's shells: a step of its ground (0 without one).
    [[nodiscard]] double shell() const;
    /// The depths finer than the planet's that detail patch `patch` is drawn
    /// with, as refine() last gave them.
    [[nodiscard]] int refined_at(std::size_t patch) const { return patch < shown_.size() ? shown_[patch] : 0; }
    /// Whether refine() left some wanted that are not built yet.
    [[nodiscard]] bool refining() const { return refining_; }

    /// One more at each upload.
    [[nodiscard]] unsigned long long revision() const { return revision_; }
    /// The farthest any face gets from the centre.
    [[nodiscard]] double highest() const { return highest_; }
    /// See opaque_radius() in culling.hpp.
    [[nodiscard]] double opaque_radius() const { return opaque_radius_; }

private:
    /// Gives the program the shadows of the last ShadowPass::cast(), or none.
    void set_shadows(double strength, const ShadowPass& shadows) const;
    /// Drops the refined patches: all of them, or those not wanted while they hold too much.
    void forget_refined(bool all = false);
    /// Draws the opaque faces or the water of the refined patches of
    /// `refined` (as PatchLevels::refined) that `keep` keeps, by their bounds.
    void draw_refined(std::span<const int> refined, bool water, const std::function<bool(const Patch&)>& keep) const;


    LitProgram program_;
    int water_pass_ = -1;
    int underwater_ = -1;
    int shadows_ = -1;
    int shadow_clips_ = -1;
    int shadow_texels_ = -1;
    Buffer faces_;  ///< the cells' triangles
    std::vector<Block> blocks_;  ///< as PreparedScene::face_blocks
    int levels_ = 1;  ///< of detail that have faces: the first ones
    unsigned long long revision_ = 0;
    double highest_ = 0.0;
    double opaque_radius_ = 0.0;
    unsigned int color_texture_ = 0;  ///< the cells' colours, then their means'
    std::size_t color_count_ = 0;     ///< cells in that texture
    ColorMeans color_means_;          ///< PreparedScene's

    std::shared_ptr<const RefineSource> refine_source_;  ///< PreparedScene::refine
    std::map<std::size_t, Refined> refined_;             ///< by detail patch
    /// Patches being built, for the scene of that revision.
    std::future<std::vector<std::pair<std::size_t, Refined>>> building_;
    unsigned long long building_revision_ = 0;
    unsigned long long frame_ = 0;
    std::vector<int> shown_;            ///< as refine() gives it
    bool refining_ = false;
};

/// The edges of the cells, as lines of one colour.
class EdgePass {
public:
    EdgePass();
    ~EdgePass();
    EdgePass(const EdgePass&) = delete;
    EdgePass& operator=(const EdgePass&) = delete;

    void upload(const SceneEdges& edges);
    /// `faces`: they are drawn too, and only the edges around them are seen.
    void draw(const Camera3D& camera, Color color, bool faces, const Lighting& lighting,
              const Atmosphere& atmosphere, View seen) const;

private:
    LitProgram program_;
    int color_ = -1;
    Buffer edges_;  ///< the ends of the cells' edges
    std::vector<Block> blocks_;
    std::size_t exposed_blocks_ = 0;  ///< the first ones: see SceneEdges::exposed
};

/// The clouds, the high clouds and the rain and snow under them: instances
/// of the faces of the planet's columns, whose geometry the GPU works out.
class CloudPass {
public:
    CloudPass();
    ~CloudPass();
    CloudPass(const CloudPass&) = delete;
    CloudPass& operator=(const CloudPass&) = delete;

    /// Replaces the planet's columns, which the clouds are drawn over.
    void upload_columns(PreparedScene& prepared);
    /// See SceneRenderer::upload_clouds() and finish_clouds().
    void upload(const CloudLayer& layer);
    void finish();
    bool load_streaks(const char* rain_path, const char* snow_path);
    /// See SceneRenderer::draw_clouds(). `levels`: of detail of each detail patch (as FacePass::draw()),
    /// or the finest there is under it.
    void draw(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere, const View& seen,
              bool clouds, bool rain, double fade, double streak_seconds, double density, double surface,
              std::span<const int> levels = {}) const;

    /// There are clouds to cast shadows.
    [[nodiscard]] bool cast_any() const;
    /// Draws what the clouds let through to a shadow box, with the blending
    /// and the depths set by the caller. `fade`: as drawn_fade() gives it.
    void draw_shadow_casters(const ShadowBox& box, double fade) const;
    /// The fade to draw the clouds with. While upload() copies new ones the
    /// clouds before are still drawn, and `fade` (that of the new ones) has
    /// begun again: those stay as their own fade left them, at its end.
    [[nodiscard]] double drawn_fade(double fade) const { return copy_.pending ? 1.0 : fade; }
    /// One more at each finish().
    [[nodiscard]] unsigned long long revision() const { return revision_; }

private:
    /// The clouds or the rain: their caps and walls, one instance each, by blocks.
    struct Buffers {
        struct Block {
            Patch patch;
            Range caps, walls;
            int shells = 0;  ///< that its cells span, at most
            int level = 0;   ///< of detail, as rendering::Block's
            int detail = -1;  ///< detail patch, as rendering::Block's
        };
        Buffer caps, walls;
        std::vector<Block> blocks;  ///< those with any face
    };
    /// Clouds on their way to the GPU (upload()), drawn from finish().
    struct Copy {
        struct Mapped {
            unsigned int buffer = 0;
            void* memory = nullptr;
            const std::vector<CloudFace>* faces = nullptr;  ///< what it gets
        };
        Buffers clouds, rain, high;
        /// Those drawn before, the caps and walls of each: refilled while
        /// large enough, since a new buffer takes longer to have than to fill.
        std::array<std::array<Buffer, 2>, 3> spares;
        std::vector<Mapped> mapped;
        /// Fills them all, on one thread: each new thread waits for the
        /// memory being freed meanwhile. Gives shadow_radius_.
        std::future<float> copy;
        bool pending = false;
    };
    /// An animation of streaks: its frames, one under the other.
    struct Streaks {
        Texture2D texture{};
        int frames = 0;

        bool load(const char* path);
    };

    /// Buffers for the faces, mapped for copy_ to fill, with their blocks.
    /// `spares`: caps and walls.
    [[nodiscard]] Buffers stage(const CloudFaces& faces, std::array<Buffer, 2>& spares);
    /// Vertex array of the buffer of a cloud's faces.
    void attach_array(Buffer& buffer) const;
    /// Sets the program to draw them with this matrix from the world to clip
    /// space, until end_faces().
    void begin_faces(const Matrix& clip, double fade, double streak_seconds) const;
    void end_faces() const;
    /// Draws the blocks `in_sight` of an eye. `both_sides`: the walls also from
    /// behind, for their streaks.
    void draw_faces(const Buffers& buffers, const std::vector<bool>& in_sight, const Vec3& eye, bool both_sides,
                    bool walls = true) const;

    LitProgram program_;
    int segments_loc_ = -1;
    int part_ = -1;
    int radii_loc_ = -1;
    int fade_ = -1;
    int cap_radius_ = -1;
    int density_ = -1;
    int least_opacity_ = -1;
    int streak_time_ = -1;
    int color_share_ = -1;
    int sheen_ = -1;
    int streak_share_ = -1;
    int rain_frames_ = -1;
    int snow_frames_ = -1;

    Buffers clouds_, rain_, high_;
    Copy copy_;
    unsigned long long revision_ = 0;
    std::vector<Cone> cones_;  ///< of each block of columns (see cloud_block_columns())
    std::vector<std::size_t> level_blocks_;  ///< PreparedScene::cloud_level_blocks
    unsigned int corner_texture_ = 0;  ///< corners of each planet column's triangle (0: no planet)
    std::vector<float> radii_;   ///< boundaries of the shells
    /// Mean height of the clouds' cells (0: none), from which all of them
    /// cast their shadows: one each column, which neither overlap nor leave gaps.
    float shadow_radius_ = 0.0f;
    Streaks rain_streaks_, snow_streaks_;
    int segments_ = 0;            ///< per edge of the clouds' caps and walls (0: not set yet)
    unsigned int indices_ = 0;    ///< their triangles, with that many
};

/// The shadows that the star casts on the faces, of the faces and of the
/// clouds: what is seen from the star, a box beside the other.
class ShadowPass {
public:
    ShadowPass();
    ~ShadowPass();
    ShadowPass(const ShadowPass&) = delete;
    ShadowPass& operator=(const ShadowPass&) = delete;

    /// See SceneRenderer::cast_shadows().
    void cast(const Vec3& eye, double eye_height, const Vec3& star_direction, bool clouds, double fade,
              const FacePass& faces, const CloudPass& cloud_pass);

    /// Else there are no shadows.
    [[nodiscard]] bool usable() const { return map_.usable; }
    [[nodiscard]] unsigned int depths() const { return map_.depths; }
    [[nodiscard]] unsigned int clouds() const { return map_.clouds; }
    [[nodiscard]] const std::array<ShadowBox, kShadowBoxes>& boxes() const { return boxes_; }

    static constexpr int kTexels = 2048;  ///< per side of a box
    /// The same for the clouds: fewer, as their shadows are soft.
    static constexpr int kCloudTexels = kTexels / 4;

private:
    /// The depths of the faces and, on its own, how much the clouds before
    /// them let through.
    struct Map {
        unsigned int framebuffer = 0;
        unsigned int depths = 0;
        unsigned int cloud_framebuffer = 0;  ///< with depths of its own, copied from the others
        unsigned int clouds = 0;
        bool tried = false;   ///< to make it: only once
        bool usable = false;

        void load();
        void release();
    };
    /// Draws on the map what the clouds let through to box `i`, whose faces'
    /// depths are drawn.
    void cast_clouds(int i, double fade, const CloudPass& cloud_pass) const;

    Program program_;
    Map map_;
    std::array<ShadowBox, kShadowBoxes> boxes_;  ///< as last drawn, each
    ShadowRefresh refresh_;
};

/// What is behind all else: the far stars and the sky of the air; and the moon.
class SkyPass {
public:
    SkyPass();
    ~SkyPass();
    SkyPass(const SkyPass&) = delete;
    SkyPass& operator=(const SkyPass&) = delete;

    bool load_stars(const char* path);
    [[nodiscard]] bool has_stars() const { return stars_.id != 0; }
    /// See SceneRenderer::stars_seen(), draw_sky() and draw_moon().
    [[nodiscard]] double stars_seen(const Camera3D& camera, const Lighting& lighting,
                                    const Atmosphere& atmosphere) const;
    void draw_sky(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere) const;
    void draw_moon(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere) const;

private:
    /// A program drawn over the whole window, from the directions of its
    /// middle, side and top (see shaders/sky.vert).
    struct WindowProgram : LitProgram {
        int ahead = -1, right = -1, above = -1;

        void load(const char* vertex_code, const char* fragment_code);
        /// Sets those directions for the camera being drawn.
        void set_window() const;
    };

    WindowProgram sky_;
    int stars_loc_ = -1;
    int star_axes_ = -1;
    Texture2D stars_{};
    unsigned int array_ = 0;  ///< a vertex array without attributes

    WindowProgram moon_;
    int moon_mvp_ = -1;
    int moon_axes_ = -1;
    int moon_albedo_ = -1;
    int planet_radius_ = -1;
};

}  // namespace rendering

}  // namespace sphorex::viewer
