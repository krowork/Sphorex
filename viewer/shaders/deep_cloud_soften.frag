#version 330
// Softens the map of the shadows of the deep planet's clouds
// (deep_cloud_shadow.frag), once each time it is drawn (CloudShadow::update())
// rather than for each pixel lit by it: a copy of it, with what the clouds let
// through in alpha as the mean of a disc of lookups between texels, as wide as
// the penumbra of the lowest of them near (the higher they are, the wider), so
// that their shadows have soft, round edges and not the square ones of their
// blocks. The penumbra is that on the ground at the level of the sea: on one
// 3 km high it would be a third of a texel narrower at most.
uniform sampler2D sharp;
uniform float ceiling;  // m
uniform float texelM;   // m
out vec4 finalColor;

// The penumbra widens by kCloudSpread of the height up to the clouds (some
// of the sun's width: edges soft, but clear to see), between kCloudPenumbraMin and
// kCloudPenumbraMax texels (some 40 m).
const float kCloudSpread = 0.004;
const float kCloudPenumbraMin = 0.3;
const float kCloudPenumbraMax = 1.0;

void main() {
    vec2 size = vec2(textureSize(sharp, 0));
    vec2 st = gl_FragCoord.xy / size;
    vec4 s = texelFetch(sharp, ivec2(gl_FragCoord.xy), 0);
    // A ring as wide as the widest penumbra tells how low they are near.
    float near = s.g;
    vec2 widest = kCloudPenumbraMax / size;
    for (int i = 0; i < 6; ++i) {
        float a = float(i) * 1.0471976;
        near = max(near, texture(sharp, st + widest * vec2(cos(a), sin(a))).g);
    }
    float lowest = (1.0 - near) * ceiling;
    vec2 r = clamp(lowest * kCloudSpread / texelM, kCloudPenumbraMin, kCloudPenumbraMax) / size;
    // The disc: its middle and a ring of 8 at 0.7 of it, each lookup
    // between texels a texel wide itself.
    float through = s.r;
    for (int i = 0; i < 8; ++i) {
        float a = (float(i) + 0.5) * 0.7853982;
        through += texture(sharp, st + 0.7 * r * vec2(cos(a), sin(a))).r;
    }
    finalColor = vec4(s.rgb, through / 9.0);
}
