// The shafts of the sun's light through the air of the deep planet, drawn
// over all but the rain and snow: the light that
// the air between the eye and what each pixel sees scatters of the sun
// where it is in the sun, and what it does not where it is in a shadow of
// the terrain or of the clouds (deep_shadows.glsl). With deep_air.glsl
// before it.
//
// Each stretch of the ray scatters towards the eye σ(h)·dt·T of the light
// that reaches it: σ its extinction there (thinner higher up), T what is
// left of it on the way to the eye. Of the sun, the haze scatters most
// forwards, in a narrow Henyey–Greenstein phase: so the air towards the sun
// shines where it is in the sun, and not where it is not, which shows the
// shafts that come down between the clouds and past the hills. That is
// added. Besides, the colour the air gives what is far (through_air()) is
// the sky's, as if all of it were in the sun; a share of it comes from the
// sun, in a wider phase, none at night and none under clouds that grey the
// sky, whose colour is already that of a sky without the sun. Where the
// air is shadowed it lacks that share: what is seen is dimmed by it.
//
// The ray is followed in kSteps stretches, the nearer the shorter, up to
// what is seen or `reach` at most, from a place that changes from pixel to
// pixel, so that the steps do not show as bands. Out of the map of the
// clouds' shadows the air is in the sun. The ray ends where it goes into a
// cloud (sun_in_air()), which hides the air behind it: the clouds are drawn
// already, and only the air before them is laid over them.
//
// The shafts change little from pixel to pixel: they are drawn at half the
// window's size, each of their pixels for one of the window's (the first
// of the two by two it covers), whose way and depth it takes, and
// deep_rays_up.frag lays them over the window.
uniform sampler2D opaqueDepth;
uniform vec3 camRight;
uniform vec3 camUp;
uniform vec3 camAhead;
uniform float tanHalf;   // of half the window's height's angle
uniform float aspect;
uniform float logFar;    // log2(1 + farthest distance)
uniform float risen;     // the share of the sun over the horizon
uniform float clearSky;  // the share of the sky that no cloud greys
uniform float reach;     // m
out vec4 finalColor;

const int kSteps = 32;
const float kWide = 0.6;     // forwardness of the phase of the sky's share
const float kNarrow = 0.8;   // of the haze's scattering of the sun
const float kHaze = 0.014;   // the sun's light the haze scatters, over its extinction
// The shadowed air dims what is behind it this much more than the air's
// extinction makes it: by it alone, a few kilometres of it over a
// sea-level visibility of 30 km dim what is behind them by a few
// hundredths only, and the shafts would hardly show.
uniform float strength;
uniform vec3 sunColor;     // of the shafts, the sun high
uniform vec3 lowSunColor;  // and low

/// Henyey–Greenstein, as a share of an even phase: 1 on average.
float phase(float g, float cosine) {
    float g2 = g * g;
    return (1.0 - g2) / pow(1.0 + g2 - 2.0 * g * cosine, 1.5);
}

void main() {
    if (risen <= 0.0) discard;
    ivec2 full = textureSize(opaqueDepth, 0);
    ivec2 pixel = min(2 * ivec2(gl_FragCoord.xy), full - 1);  // the window's
    vec2 st = (vec2(pixel) + 0.5) / vec2(full);
    vec3 dir = normalize(camAhead + (st.x * 2.0 - 1.0) * tanHalf * aspect * camRight + (st.y * 2.0 - 1.0) * tanHalf * camUp);
    float depth = texelFetch(opaqueDepth, pixel, 0).r;
    float far = depth >= 1.0 ? reach : min(exp2(depth * logFar) - 1.0, reach);
    float towards = dot(dir, sunDir);
    // The sky's share from the sun; the sun's colour, redder when low.
    float share = risen * clearSky * clamp(0.25 + 0.35 * phase(kWide, towards), 0.0, 0.9);
    float low = exp(-max(dot(sunDir, eyeUp), 0.0) / 0.08);
    vec3 sun = mix(sunColor, lowSunColor, low) * risen * kHaze * phase(kNarrow, towards);

    float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    vec3 taken = vec3(0.0);  // optical depth from the eye
    vec3 shining = vec3(0.0);
    float lacking = 0.0;
    float before = 0.0;
    for (int i = 0; i < kSteps; ++i) {
        float f = (float(i) + jitter) / float(kSteps);
        float t = far * f * f;
        float dt = t - before;
        before = t;
        float h = height_along(dir, t);
        vec3 at = dir * t;
        bool cloud;
        float through = sun_in_air(at, h, cloud);
        if (cloud) break;
        vec3 sigma = airSigma * exp(-h / airScale) * airTint;
        taken += sigma * dt;
        float lit = through * terrain_lit(at, vec3(0.0), false);
        vec3 scattered = sigma * dt * exp(-taken);
        shining += scattered * lit;
        lacking += dot(scattered, vec3(1.0 / 3.0)) * (1.0 - lit);
    }
    // Premultiplied: the haze's light added, what is seen dimmed.
    finalColor = vec4(sun * shining, clamp(strength * share * lacking, 0.0, 1.0));
}
