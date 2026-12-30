#version 330
// The puffs of the explosions (deep_puffs.cpp): a square each, facing the eye.
layout(location = 0) in vec3 vertexPosition;  // from the eye (m)
layout(location = 1) in vec2 vertexCorner;    // from the middle of the puff, −1 … 1
layout(location = 2) in float vertexRadius;   // m
layout(location = 3) in vec4 vertexColor;     // lit, and how thick it is in its middle
uniform mat4 viewProj;
out vec3 rel;
out vec2 corner;
flat out float radius;
flat out vec4 tint;
void main() {
    rel = vertexPosition;
    corner = vertexCorner;
    radius = vertexRadius;
    tint = vertexColor;
    gl_Position = viewProj * vec4(rel, 1.0);
}
