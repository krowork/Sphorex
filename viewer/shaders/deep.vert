#version 330
// The chunks of a planet of cells of a metre (deep_renderer.cpp). Their
// vertices are relative to their chunk, which is drawn from where it is less
// where the eye is (`offset`, taken in doubles): the world is never in floats
// but around the eye. The view only turns.
//
// Drawn in a list (mesh_arena.hpp), each chunk gives its offset, its cells'
// thickness, how far its ground stands over the true one, its grid of cells and
// where it is cut as attributes (chunkOffset, chunkCells, chunkAcross,
// chunkAlong, chunkFold, chunkCut*), and the uniforms are 0; drawn one by one, the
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
layout(location = 1) in vec4 vertexPacked;  // ChunkVertex::packed, by bytes
layout(location = 5) in vec4 chunkAcross;  // cellAcross
layout(location = 6) in vec4 chunkAlong;   // cellAlong
layout(location = 7) in vec3 chunkCutA;
layout(location = 8) in vec3 chunkCutB;
layout(location = 9) in vec3 chunkCutC;
layout(location = 10) in vec3 chunkCutD;
layout(location = 11) in vec4 chunkCutAway;
layout(location = 12) in vec2 chunkCutHeights;  // cutLow, cutHigh
layout(location = 13) in vec3 chunkOffset;
layout(location = 15) in vec4 chunkFold;  // cellFold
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
// The grid of cells of the chunk (cell_tones.hpp's CellGrid): what gives the
// columns of a place in it, with its seed, the layer of the first and `off`. Of what falls in
// steps, so many cells down.
uniform vec4 cellAcross, cellAlong, cellFold;
uniform float movedCells;
out vec3 inCell;  // columns and layer: between two whole numbers, those of a cell
flat out float cellSeed;
out float elevation;    // over the sea level, about (m)
out float occluded;     // how much of what is around the corner hides the sky from it, 0 to 1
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
vec3 turnBack(vec3 v) { return v + 2.0 * cross(turned.xyz, cross(turned.xyz, v) - turned.w * v); }
// ChunkVertex::normal(): the direction on the folded octahedron, 10 bits each
// coordinate, then 2 bits for how many cells under its top a skirt's vertex is.
vec3 unpack_normal(uint bits) {
    vec2 p = vec2(float(bits & 1023u), float(bits >> 10 & 1023u)) / 511.0 - 1.0;
    float z = 1.0 - abs(p.x) - abs(p.y);
    if (z < 0.0) p = (1.0 - abs(p.yx)) * vec2(p.x < 0.0 ? -1.0 : 1.0, p.y < 0.0 ? -1.0 : 1.0);
    return normalize(vec3(p, z)) / (1.0 + float(bits >> 20 & 3u));
}
const float kIntoCell = 0.25;  // of its thickness
void main() {
    uvec4 bytes = uvec4(vertexPacked + 0.5);
    uint bits = bytes.x | bytes.y << 8 | bytes.z << 16;
    vec3 vertexNormal = unpack_normal(bits);
    occluded = float(bits >> 22 & 3u) / 3.0;
    // One of each two is 0: the sums are exact.
    rel = turn(vertexPosition) + (offset + chunkOffset);
    laid = vertexPosition + (offset + chunkOffset + fallen);
    laidNormal = vertexNormal;
    float cell = cellM + chunkCells.x;
    overGround = groundOver + chunkCells.y;
    cellThick = cell;
    // The layer by the height over the chunk's origin, on a sphere. A little into
    // the cell, or a face would be between two.
    vec4 across = cellAcross + chunkAcross, along = cellAlong + chunkAlong, fold = cellFold + chunkFold;
    vec3 within = vertexPosition - kIntoCell * cell * vertexNormal;
    vec3 middle = eyeWorld + offset + chunkOffset;
    float radius = length(middle);
    float over = dot(within, turnBack(middle)) / radius;
    over += (dot(within, within) - over * over) / (2.0 * radius);
    float folded = max(dot(fold.xyz, within), 0.0) + fold.w;
    inCell = vec3(dot(across.xyz, within) + folded, dot(along.xyz, within) - folded,
                  cell > 0.0 ? over / cell + along.w + movedCells : 0.0);
    cellSeed = across.w;
    normal = turn(vertexNormal);
    vec3 world = eyeWorld + rel;
    up = normalize(world);
    float height = length(world) - seaRadius;
    elevation = height + (1.0 / max(length(vertexNormal), 0.1) - 1.0) * cell;
    marked = int(bytes.w);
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
