#version 330
// The shadows of the deep planet's clouds, as the sun sees them: a map
// on the ground around the eye, along its rays
// (DeepRenderer::draw_cloud_shadow()), each texel one of its rays. The faces of the clouds' blocks (deep.vert's) are
// drawn into it, both sides, in two passes:
//  0. Red: what the faces on the ray let through, multiplied: each lets
//     through what its genus' opacity does not take, kShade of it, so that
//     a ray through a cloud, through two of its faces, keeps a little.
//  1. Green and blue: the lowest of them (as one less its share of the
//     ceiling) and the highest, the most of each kept.
// While one sky fades into the next, each face lets through what it does
// to the power of the share of its depth drawn (deep.frag's depthShare), so
// the shadow of a cloud both skies have stays, and the rest come and go.
// A point of the ground over the highest is in the sun, under the lowest
// in the shadow (deep_shadows.glsl). Faces far behind the map from the
// sun, under the horizon of the ground they would shadow, are left out.
in vec3 rel;
in vec3 normal;
in vec3 up;
in float elevation;
flat in int marked;  // the contents: none of the sky is sheltered (deep_mesh.hpp)
uniform int pass;
uniform vec4 skyLook[18];  // colour and opacity, by the contents less 32
uniform vec3 mapCenter;    // from the eye (m)
uniform vec3 sunDir;
uniform float ceiling;     // no weather over this height (m); the heights kept are shares of it
uniform float backReach;   // m
uniform float depthShare;  // 0 … 1
out vec4 finalColor;

const float kShade = 0.8;

void main() {
    if (dot(rel - mapCenter, sunDir) < -backReach) discard;
    if (pass == 0) {
        float a = skyLook[clamp(marked - 32, 0, 17)].a;
        finalColor = vec4(pow(1.0 - kShade * a, depthShare), 1.0, 1.0, 1.0);
    } else {
        float h = clamp(elevation / ceiling, 0.0, 1.0);
        finalColor = vec4(1.0, 1.0 - h, h, 1.0);
    }
}
