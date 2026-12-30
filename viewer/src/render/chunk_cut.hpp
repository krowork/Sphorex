// Sphorex Viewer — where a chunk that stands in for finer ones is cut, to be
// drawn only in their place (DeepWorld::parts()): the planes that
// shaders/deep.vert keeps its vertices' distances from (gl_ClipDistance).
#pragma once

#include "render/mesh_arena.hpp"
#include "render/shader_program.hpp"
#include "scene/deep_world.hpp"

#include <sphorex/sphorex.hpp>

namespace sphorex::viewer {

/// A part of a chunk as the shader takes it, from an eye.
[[nodiscard]] MeshArena::Cut cut_of(const DeepBall& ball, const ChunkPart& part, const Vec3& eye, double sea_radius);

/// A ball (from the planet's centre) that holds what is drawn of a part of a
/// chunk whose mesh is within `reach` of `origin`.
struct PartBall {
    Vec3 centre;
    double radius = 0.0;
};
[[nodiscard]] PartBall ball_of(const DeepBall& ball, const ChunkPart& part, const Vec3& origin, double reach);

/// Where the cut's uniforms are in a program of deep.vert, for the chunks
/// drawn one by one; those in a list have it in their MeshArena::Chunk.
struct CutUniforms {
    int a = -1, b = -1, c = -1, d = -1, away = -1, low = -1, high = -1;
    [[nodiscard]] static CutUniforms of(const Program& program);
    /// For the program in use. A Cut{} cuts nothing.
    void set_in_use(const Program& program, const MeshArena::Cut& cut) const;
};

}  // namespace sphorex::viewer
