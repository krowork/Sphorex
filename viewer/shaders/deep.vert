#version 330
// The chunks of a planet of cells of a metre (deep_renderer.cpp). Their
// vertices are relative to their chunk, which is drawn from where it is less
// where the eye is (`offset`, taken in doubles): the world is never in floats
// but around the eye. The view only turns.
//
// A skirt's vertices are as high as the top of the ground they hang from
// (deep_mesh.hpp): k cells under it, their normals are 1 / (1 + k) long.
layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec3 vertexNormal;
layout(location = 2) in float vertexContents;
uniform mat4 viewProj;
uniform vec3 offset;    // the chunk's origin less the eye
uniform vec3 eyeWorld;  // the eye from the planet's centre
out vec3 rel;           // from the eye
out vec3 normal;
out vec3 up;
out float elevation;    // over the sea level, about (m)
flat out int contents;
uniform float seaRadius;
uniform float cellM;    // the thickness of the chunk's cells (m); 0: the skirts' vertices as they are
void main() {
    rel = vertexPosition + offset;
    normal = vertexNormal;
    vec3 world = eyeWorld + rel;
    up = normalize(world);
    elevation = length(world) - seaRadius + (1.0 / max(length(vertexNormal), 0.1) - 1.0) * cellM;
    contents = int(vertexContents + 0.5);
    gl_Position = viewProj * vec4(rel, 1.0);
}
