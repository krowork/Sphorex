#include "render/chunk_cut.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace sphorex::viewer {

namespace {

Vec3 to_vec3(const std::array<float, 3>& v) { return {v[0], v[1], v[2]}; }

}  // namespace

MeshArena::Cut cut_of(const DeepBall& ball, const ChunkPart& part, const Vec3& eye, double sea_radius) {
    const ChunkBounds b = ball.bounds(part.within);
    MeshArena::Cut cut;
    for (int e = 0; e < 4; ++e) {
        // The plane through the planet's centre and an edge, facing in; from
        // the difference of its ends, which are near each other.
        const auto [u, v] = b.quad.edge(e);
        const Vec3 n = cross(u, v - u).normalized();
        const auto i = static_cast<std::size_t>(e);
        cut.inward[i] = {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)};
        cut.away[i] = static_cast<float>(dot(n, eye));
    }
    if (part.layer) {
        cut.low = static_cast<float>(b.r_inner - sea_radius);
        cut.high = static_cast<float>(b.r_outer - sea_radius);
    }
    return cut;
}

PartBall ball_of(const DeepBall& ball, const ChunkPart& part, const Vec3& origin, double reach) {
    const ChunkBounds b = ball.bounds(part.within);
    const Cone cone = cone_of(b.quad);
    // Across, the quad's; along the radius, up to all the mesh's reach.
    const double radius = origin.length();
    const double across = 2.0 * (radius + reach) * std::sin(0.5 * std::min(cone.angle, 3.0));
    const double chunk_m = ball.shell_thickness() * std::ldexp(static_cast<double>(kChunkLayers), part.key.level);
    const PartBall out{cone.axis * radius, across + std::min(reach, chunk_m)};
    return out.radius < reach ? out : PartBall{origin, reach};
}

CutUniforms CutUniforms::of(const Program& program) {
    const auto at = [&](const char* name) { return program.location(name); };
    return {.a = at("cutA"), .b = at("cutB"), .c = at("cutC"), .d = at("cutD"), .away = at("cutAway"), .low = at("cutLow"),
            .high = at("cutHigh")};
}

void CutUniforms::set_in_use(const Program& program, const MeshArena::Cut& cut) const {
    program.set_in_use(a, to_vec3(cut.inward[0]));
    program.set_in_use(b, to_vec3(cut.inward[1]));
    program.set_in_use(c, to_vec3(cut.inward[2]));
    program.set_in_use(d, to_vec3(cut.inward[3]));
    program.set_in_use(away, cut.away);
    program.set_in_use(low, cut.low);
    program.set_in_use(high, cut.high);
}

}  // namespace sphorex::viewer
