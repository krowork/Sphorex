#version 330
// The chunks of a planet of cells of a metre (deep_renderer.cpp). Their
// vertices are relative to their chunk, which is drawn from where it is less
// where the eye is (`offset`, taken in doubles): the world is never in floats
// but around the eye. The view only turns.
//
// Drawn in a list (mesh_arena.hpp), each chunk gives its offset, its cells'
// thickness and how far its ground stands over the true one as attributes
// (chunkOffset, chunkCells), and the uniforms are 0; drawn one by one, the
// uniforms give them, and the attributes are not in the vertex array: 0.
//
// A skirt's vertices are as high as the top of the ground they hang from
// (deep_mesh.hpp): k cells under it, their normals are 1 / (1 + k) long.
layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec3 vertexNormal;
layout(location = 2) in float vertexContents;
layout(location = 12) in vec3 chunkOffset;
layout(location = 13) in vec2 chunkCells;  // cellM, groundOver
uniform mat4 viewProj;
uniform vec3 offset;    // the chunk's origin less the eye
uniform vec3 eyeWorld;  // the eye from the planet's centre
out vec3 rel;           // from the eye
out vec3 normal;
out vec3 up;
out float elevation;    // over the sea level, about (m)
flat out int contents;
flat out float overGround;  // groundOver, for deep.frag
uniform float seaRadius;
uniform float cellM;    // the thickness of the chunk's cells (m); 0: the skirts' vertices as they are
uniform float groundOver;
void main() {
    // One of each two is 0: the sums are exact.
    rel = vertexPosition + (offset + chunkOffset);
    float cell = cellM + chunkCells.x;
    overGround = groundOver + chunkCells.y;
    normal = vertexNormal;
    vec3 world = eyeWorld + rel;
    up = normalize(world);
    elevation = length(world) - seaRadius + (1.0 / max(length(vertexNormal), 0.1) - 1.0) * cell;
    contents = int(vertexContents + 0.5);
    gl_Position = viewProj * vec4(rel, 1.0);
}
