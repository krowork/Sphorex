#version 330
// What is far blurred, on the surface: the window's pixels spread over
// those around them the more the farther they are, along a direction (each
// way across the window, one after the other).
//
// The distance of each pixel is that deep.frag gave it (seenDepth): of the
// ground, with those of the clouds blended over it by their opacity; the
// sky's is 1. A pixel spreads by σ = mostPx · (1 − exp(−d / blurM)) at a
// distance d (a gaussian of that deviation, in pixels), and the binoculars
// show what is far as if `zoom` times nearer.
//
// Each takes from those around it by the lesser σ of the two, so that what
// is near and sharp does not spread over what is far behind it, nor what
// is far and blurred over the edges of what is near in front of it. The sky
// spreads by none of its own: the stars, the sun and the moon stay sharp,
// but over the horizon it takes of the ground by the ground's σ, and the
// ground of it.
//
// The σ of each pixel is worked out once, before (`making`: into a map of
// them, of half floats, the sky's −1), and both ways read it.
in vec2 uv;
uniform sampler2D picture;
uniform sampler2D seen;    // deep.frag's seenDepth: log2(1 + d) / logFar
uniform vec2 direction;    // (1, 0) or (0, 1)
uniform float logFar;
uniform float blurM;       // m
uniform float mostPx;      // the greatest σ, in the window's pixels
uniform float zoom;
uniform int reach;         // pixels taken each way
uniform sampler2D sigmas;  // the σ of each pixel, made first
uniform int making;        // 1: makes them, from `seen`
out vec4 finalColor;

const float kSky = 1e6;  // the σ of the sky, larger than any other

float sigma_of(ivec2 p) {
    float s = texelFetch(seen, p, 0).r;
    if (s >= 0.9999) return kSky;
    float d = (exp2(s * logFar) - 1.0) / zoom;
    return mostPx * (1.0 - exp(-d / blurM));
}

float sigma_at(ivec2 p) {
    float s = texelFetch(sigmas, p, 0).r;
    return s < 0.0 ? kSky : s;
}

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    if (making == 1) {
        float s = sigma_of(at);
        finalColor = vec4(s >= kSky ? -1.0 : s);
        return;
    }
    ivec2 size = textureSize(picture, 0);
    float own = sigma_at(at);
    vec4 sum = texelFetch(picture, at, 0);
    float total = 1.0;
    ivec2 step = ivec2(direction);
    for (int k = 1; k <= reach; ++k) {
        for (int side = -1; side <= 1; side += 2) {
            ivec2 p = clamp(at + side * k * step, ivec2(0), size - 1);
            float s = min(own, sigma_at(p));
            if (s >= kSky || s < 0.05) continue;
            float w = exp(-0.5 * float(k * k) / (s * s));
            sum += w * texelFetch(picture, p, 0);
            total += w;
        }
    }
    finalColor = vec4((sum / total).rgb, 1.0);
}
