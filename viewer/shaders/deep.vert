#version 330
// The chunks of a planet of cells of a metre (deep_renderer.cpp). Their
// vertices are relative to their chunk, which is drawn from where it is less
// where the eye is (`offset`, taken in doubles): the world is never in floats
// but around the eye. The view only turns.
//
// Drawn in a list (mesh_arena.hpp), each chunk gives its offset, its cells'
// thickness, how far its ground stands over the true one and where it is cut
// as attributes (chunkOffset, chunkCells, chunkCut*), and the uniforms are 0; drawn one by one, the
// uniforms give them, and the attributes are not in the vertex array: 0.
//
// A chunk that stands in for finer ones is drawn only in their place: within
// four planes through the planet's centre and, if cutHigh is over cutLow,
// between those heights over the sea level (chunk_cut.hpp). All 0, it is whole.
// With cutHigh under cutLow, only its ground is drawn, without what grows on it.
//
// A skirt's vertices are as high as the top of the ground they hang from
// (deep_mesh.hpp): k cells under it, their normals are 1 / (1 + k) long.
layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec3 vertexNormal;
layout(location = 2) in float vertexContents;
layout(location = 7) in vec3 chunkCutA;
layout(location = 8) in vec3 chunkCutB;
layout(location = 9) in vec3 chunkCutC;
layout(location = 10) in vec3 chunkCutD;
layout(location = 11) in vec4 chunkCutAway;
layout(location = 12) in vec2 chunkCutHeights;  // cutLow, cutHigh
layout(location = 13) in vec3 chunkOffset;
layout(location = 14) in vec2 chunkCells;  // cellM, groundOver
uniform mat4 viewProj;
uniform vec3 offset;    // the chunk's origin less the eye
uniform vec3 eyeWorld;  // the eye from the planet's centre
// Of what falls (falling_cells.hpp): how it has turned about the chunk's
// origin, by a unit quaternion (0: not), and where that origin was, from where
// it is now, for its texture and its grain to go with it.
uniform vec4 turned;
uniform vec3 fallen;
out vec3 rel;           // from the eye
out vec3 laid;          // rel, where it was
out vec3 laidNormal;
out vec3 normal;
out vec3 up;
out float elevation;    // over the sea level, about (m)
flat out int marked;  // the contents, marked if sheltered (deep_mesh.hpp)
flat out float overGround;  // groundOver, for deep.frag
flat out float cellThick;   // the thickness of its cells (m)
uniform float seaRadius;
uniform float cellM;    // the thickness of the chunk's cells (m); 0: the skirts' vertices as they are
uniform float groundOver;
uniform vec3 cutA, cutB, cutC, cutD;  // the planes' normals, facing in
uniform vec4 cutAway;           // how far within each the eye is (m)
uniform float cutLow, cutHigh;
uniform ivec3 growing;          // the materials that grow on the ground, by bit
const int kShelteredMark = 168;  // deep_mesh.hpp
out float gl_ClipDistance[6];
vec3 turn(vec3 v) { return v + 2.0 * cross(turned.xyz, cross(turned.xyz, v) + turned.w * v); }
void main() {
    // One of each two is 0: the sums are exact.
    rel = turn(vertexPosition) + (offset + chunkOffset);
    laid = vertexPosition + (offset + chunkOffset + fallen);
    laidNormal = vertexNormal;
    float cell = cellM + chunkCells.x;
    overGround = groundOver + chunkCells.y;
    cellThick = cell;
    normal = turn(vertexNormal);
    vec3 world = eyeWorld + rel;
    up = normalize(world);
    float height = length(world) - seaRadius;
    elevation = height + (1.0 / max(length(vertexNormal), 0.1) - 1.0) * cell;
    marked = int(vertexContents + 0.5);
    vec4 away = cutAway + chunkCutAway;
    gl_ClipDistance[0] = dot(cutA + chunkCutA, rel) + away.x;
    gl_ClipDistance[1] = dot(cutB + chunkCutB, rel) + away.y;
    gl_ClipDistance[2] = dot(cutC + chunkCutC, rel) + away.z;
    gl_ClipDistance[3] = dot(cutD + chunkCutD, rel) + away.w;
    float low = cutLow + chunkCutHeights.x;
    float high = cutHigh + chunkCutHeights.y;
    int contents = marked >= kShelteredMark ? marked - kShelteredMark : marked;
    bool grows = contents < 96 && (growing[contents / 32] >> (contents % 32) & 1) != 0;
    gl_ClipDistance[4] = high > low ? height - low : (high < low && grows ? -1.0 : 0.0);
    gl_ClipDistance[5] = high > low ? high - height : 0.0;
    gl_Position = viewProj * vec4(rel, 1.0);
}
