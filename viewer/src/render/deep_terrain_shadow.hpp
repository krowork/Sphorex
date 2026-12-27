// Sphorex Viewer — the shadows that a deep planet's terrain casts: the map of
// its depths as the sun sees them, drawn over some frames, and how the lit
// programs read it (shaders/deep_shadows.glsl).
#pragma once

#include "render/chunk_cut.hpp"
#include "render/gpu_mesh.hpp"
#include "render/gpu_object.hpp"
#include "render/mesh_arena.hpp"
#include "render/shader_program.hpp"
#include "scene/deep_camera.hpp"
#include "scene/deep_world.hpp"
#include "scene/flat_key_map.hpp"
#include "scene/shadow_grid.hpp"

#include <raylib.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace sphorex::viewer {

/// The depths of the ground's faces drawn as the sun sees them, in a near and
/// a far box around the eye (shaders/deep_depth.frag), each when the sun or
/// the eye have changed enough since it was drawn, or the chunks drawn within
/// it; none with the sun under the horizon. A box is drawn over some frames,
/// so many triangles in each, aside, and the last stays in the map until it is
/// whole: at once it took as long as two frames of the GPU, in cells of 0.3 m
/// among trees, several times a second.
class TerrainShadow {
public:
    /// Makes the program and the map (none if the GPU cannot make it).
    TerrainShadow();

    /// What casts them.
    struct Casters {
        const DeepWorld& world;  ///< its casting() chunks
        const FlatKeyMap<GpuMesh>& meshes;  ///< of those on the GPU
        MeshArena& arena;  ///< which holds them
        std::size_t uploads = 0;  ///< meshes sent to the GPU so far
    };
    /// Before each frame is drawn: draws what is to be of the boxes, for the
    /// sun in this direction (unit).
    void update(const Casters& casters, const DeepCamera& camera, const Vec3& sun);
    /// The meshes are of another world from now on: what was being drawn is
    /// dropped.
    void forget() { drawing_.reset(); }
    /// Has each box drawn whole in one frame: for pictures, which wait for
    /// them, and need no even frames.
    void draw_at_once(bool at_once) { at_once_ = at_once; }
    /// Was some of the map to be drawn again in the last update()?
    [[nodiscard]] bool changing() const noexcept { return waiting_; }

    /// Where a program's uniforms of them are (deep_shadows.glsl).
    struct Uniforms {
        int map = -1, clip = -1, shift = -1, texel = -1, on = -1;
        [[nodiscard]] static Uniforms of(const Program& program);
    };
    /// Sets the map as drawn, from the eye now, at its texture slot
    /// (deep_render::kTerrainSlot).
    void set(const Program& program, const Uniforms& at, const Vec3& eye) const;

private:
    /// A box as it was drawn: from where, by what sun and chunks, at what
    /// time, and from the eye then to the map's coordinates (clip space).
    struct Box {
        bool drawn = false;
        Vec3 eye;
        Vec3 watched;  ///< DeepCamera::watched(), which it is around
        ShadowGrid grid;  ///< of its texels, across the rays of the sun it was drawn by
        Vec3 centre;  ///< from the planet's centre
        std::vector<ChunkKey> chunks;  ///< all those drawn then
        std::vector<ChunkPart> parts;  ///< DeepWorld::parts() then
        std::size_t uploads = 0;
        /// The meshes drawn into it (GpuMesh::serial), sorted, and of
        /// those drawn in part, the parts: it is drawn again for other chunks
        /// only if those within it change.
        std::vector<std::uint64_t> meshes;
        std::vector<ChunkPart> cuts;
        double time = 0.0;
        Matrix clip{};
        double texel = 1.0;  ///< m
    };
    /// The box being drawn, to the framebuffer of one box beside the map.
    struct Drawing {
        std::size_t k = 0;
        Box box;
        std::vector<ChunkKey> chunks;  ///< to draw into it
        std::size_t next = 0;          ///< in chunks
        bool whole = false;            ///< in one frame
        bool cleared = false;
    };

    /// Is what box k holds too far from what it should to wait for it?
    [[nodiscard]] bool lost(std::size_t k, const Vec3& sun, const Vec3& watched) const;
    /// Should box k be drawn again? (It remembers the chunks it need not be
    /// drawn again for.)
    [[nodiscard]] bool stale(std::size_t k, const Casters& casters, const Vec3& sun, const Vec3& watched);
    /// The chunks drawn that reach into box k around a centre (from the
    /// planet's centre): across the sun's rays of `grid` within its sides,
    /// and along them within its depth.
    [[nodiscard]] static std::vector<ChunkKey> chunks_within(std::size_t k, const Casters& casters,
                                                             const ShadowGrid& grid, const Vec3& centre);
    /// Begins to draw box k as it is now, in place of any being drawn.
    void begin(std::size_t k, const Casters& casters, const DeepCamera& camera, const Vec3& sun, bool whole);
    /// Draws up to some `left` triangles of the box being drawn (all of it if
    /// `whole`), and takes them from `left`; true once it is in the map.
    bool go_on(const Casters& casters, std::size_t& left);

    Program program_;  ///< of the depths (deep.vert's), and its uniforms
    int view_proj_ = -1, offset_ = -1, eye_world_ = -1, sea_radius_ = -1;
    CutUniforms cut_uniforms_;
    GpuTexture map_;  ///< each box beside the last
    GpuFramebuffer frame_;
    GpuTexture aside_;  ///< of the box being drawn
    GpuFramebuffer aside_frame_;
    std::array<Box, 2> boxes_{};
    std::optional<Drawing> drawing_;
    bool at_once_ = false;
    bool waiting_ = false;  ///< changing()
    std::size_t last_ = 1;  ///< the box drawn last: the other goes first
};

}  // namespace sphorex::viewer
