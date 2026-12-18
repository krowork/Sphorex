#version 330
// The shafts of light (deep_rays.frag), drawn at half the window's size,
// laid over the window's pixels: from the four of theirs around each, as
// near as each is (bilinear), and as near as its depth is to the pixel's,
// so that those of what is far do not spread over the edges of what is
// near, nor those of what is near over the sky behind it. The depth of each
// is that of the window's pixel it read (deep_rays.frag's halfDepth()).
in vec2 uv;
uniform sampler2D rays;         // premultiplied, of half the window's size
uniform sampler2D opaqueDepth;  // the window's
out vec4 finalColor;

// How much a difference of depth (of log2 of the distance over that of
// the farthest) weighs against being near: one of 0.002 (some 4% of the
// distance) halves it.
const float kDepthTolerance = 0.002;

void main() {
    ivec2 size = textureSize(rays, 0);
    ivec2 full = textureSize(opaqueDepth, 0);
    float depth = texelFetch(opaqueDepth, ivec2(gl_FragCoord.xy), 0).r;
    vec2 at = gl_FragCoord.xy * 0.5 - 0.5;
    ivec2 first = ivec2(floor(at));
    vec2 f = at - vec2(first);
    vec4 sum = vec4(0.0);
    float total = 0.0;
    for (int j = 0; j < 2; ++j) {
        for (int i = 0; i < 2; ++i) {
            ivec2 t = clamp(first + ivec2(i, j), ivec2(0), size - 1);
            float d = texelFetch(opaqueDepth, min(2 * t, full - 1), 0).r;
            float w = (i == 0 ? 1.0 - f.x : f.x) * (j == 0 ? 1.0 - f.y : f.y);
            w = (w + 1e-3) / (1.0 + abs(d - depth) / kDepthTolerance);
            sum += w * texelFetch(rays, t, 0);
            total += w;
        }
    }
    finalColor = sum / total;
}
