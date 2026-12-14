in vec3 fragPosition;
in vec3 fragNormal;
in vec4 fragColor;
in float fragWaterShells;
out vec4 finalColor;
// 1 in the water's own pass, where open water lets the light from behind
// through (else the faces are opaque).
uniform int waterPass;
// The water around an eye under it: its colour (lit as the eye) and how much
// of the light it takes per unit of the way (0: the eye is not under water).
uniform vec4 underwater;
uniform float shadows;  // from 0 = none to 1
uniform sampler2DShadow shadowMap;  // a box beside the other
uniform sampler2D cloudMap;         // what the clouds let through, the same
uniform mat4 shadowClips[SHADOW_BOXES];
uniform float shadowTexels[SHADOW_BOXES];

// The mean of three bilinear lookups a texel apart, at x - 1, x and x + 1
// (in texels), weighs the four texels under them by 1 - f, 1, 1 and f. Two
// bilinear lookups weigh them alike: one between the first two, the other
// between the last two. Where they are, and their weights (3 in all).
void three_as_two(float x, out vec2 at, out vec2 weight) {
    float t = floor(x - 0.5), f = x - 0.5 - t;
    weight = vec2(2.0 - f, 1.0 + f);
    at = vec2(t - 0.5 + 1.0 / weight.x, t + 1.5 + f / weight.y);
}

// The mean of the 3 × 3 lookups a texel apart around `at`, from 2 × 2.
float star_through_faces(vec3 at) {
    vec2 size = vec2(textureSize(shadowMap, 0));
    vec2 x, y, wx, wy;
    three_as_two(at.x * size.x, x, wx);
    three_as_two(at.y * size.y, y, wy);
    float seen = 0.0;
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 2; ++j) {
            seen += wx[i] * wy[j] * textureLod(shadowMap, vec3(vec2(x[i], y[j]) / size, at.z), 0.0);
        }
    }
    return seen / 9.0;
}

float star_through_clouds(vec2 at) {
    vec2 size = vec2(textureSize(cloudMap, 0));
    vec2 x, y, wx, wy;
    three_as_two(at.x * size.x, x, wx);
    three_as_two(at.y * size.y, y, wy);
    float seen = 0.0;
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 2; ++j) seen += wx[i] * wy[j] * textureLod(cloudMap, vec2(x[i], y[j]) / size, 0.0).r;
    }
    return seen / 9.0;
}

// Share of the star seen from a point, by the finest box that it is in.
float star_seen(vec3 position, vec3 n) {
    float margin = 1.0 - 8.0 / float(textureSize(shadowMap, 0).y);
    for (int i = 0; i < SHADOW_BOXES; ++i) {
        // From a little over the face, so that it casts none on itself.
        vec3 at = (shadowClips[i] * vec4(position + 2.5 * shadowTexels[i] * n, 1.0)).xyz;
        // Past its far side it lacks some of what casts on the point.
        if (max(abs(at.x), abs(at.y)) > margin || at.z > 1.0) continue;
        at = 0.5 * at + 0.5;
        at.x = (at.x + float(i)) / float(SHADOW_BOXES);
        // Each softened over 3 × 3 of its own texels: those of the clouds are
        // four times as large, so that they hardly change under those of the faces.
        // Both read at once, even in the shade of the faces: waiting for
        // the first before the second costs more than the second.
        return star_through_faces(at) * star_through_clouds(at.xy);
    }
    return 1.0;
}

// The star mirrored by the water around a face's place: a sharp glint and
// a broad sheen round it, stronger the more aslant the water is seen
// (Fresnel). Only on the top of the water, which is level whatever the
// slope of the triangles that stand for it: its normal is the vertical.
vec3 glint(vec3 position, vec3 n, float lit) {
    vec3 up = normalize(position);
    if (dot(n, up) < 0.9) return vec3(0.0);  // the walls of a cut
    vec3 l = normalize(sunDir);
    vec3 v = normalize(viewPos - position);
    float facing = dot(up, v);
    if (facing <= 0.0) return vec3(0.0);
    float day = smoothstep(-0.04, 0.04, dot(up, l)) * past_moon(position);
    float nh = max(dot(up, normalize(l + v)), 0.0);
    float fresnel = 0.02 + 0.98 * pow(1.0 - facing, 5.0);
    float mirrored = WATER_GLINT * pow(nh, WATER_GLINT_POWER) + WATER_SHEEN * pow(nh, WATER_SHEEN_POWER);
    return STARLIGHT * (mirrored * mix(0.4, 1.0, fresnel) * day * lit);
}

void main() {
    vec3 n = normalize(fragNormal);
    float lit = shadows > 0.0 && lightMode == 1 && dot(n, sunDir) > 0.0 ? mix(1.0, star_seen(fragPosition, n), shadows) : 1.0;
    vec3 color = fragColor.rgb * light(fragPosition, n, lit);
    // The faces are opaque: their alpha says how glossy they are (with_gloss()).
    float gloss = 1.0 - fragColor.a;
    if (gloss > 0.0 && lightMode == 1) color += gloss * glint(fragPosition, n, lit);
    color = through_air(color, fragPosition);
    if (underwater.w > 0.0) {
        vec3 deep = underwater.rgb * light(viewPos, normalize(viewPos), 1.0);
        color = mix(deep, color, exp(-underwater.w * length(fragPosition - viewPos)));
    }
    // Open water shows what is under it, less the deeper it is and the more
    // aslant it is seen; ice does not.
    float opacity = 1.0;
    if (waterPass == 1) {
        // Seen aslant, the way down to the ground under it is longer.
        float steep = abs(dot(normalize(viewPos - fragPosition), normalize(fragPosition)));
        float cells = max(fragWaterShells, 1.0) / max(steep, 0.02);
        float taken = min(1.0 - pow(1.0 - WATER_SHELL_OPACITY, cells), WATER_MOST_OPACITY);
        opacity = mix(1.0, taken, gloss);
    }
    finalColor = vec4(color, opacity);
}
