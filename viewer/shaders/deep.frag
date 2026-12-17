// Opaque faces (mode 0), water (mode 1), the cells of the sky (mode 2:
// clouds, rain and snow, deep_clouds.hpp) and the streaks of the rain or
// snow around the eye (mode 3) of the deep planet.
//
// Depth: the distance from the eye on a logarithmic scale, so that a depth
// buffer of 24 bits keeps a part in a million from 5 cm to 10^8 m.
//
// Water is drawn after the rest, from both sides, blended. It is tested by
// hand against the depths of what was drawn (opaqueDepth), and lets through
// what is behind it as light through water does (Beer-Lambert): exp(-σ·d)
// over the way d from its face to what is behind it. Seen from under it, the
// eye's own water dims everything by the way to it (underwater), and so does
// the cloud the eye is in (haze).
//
// The sky's cells are blended over all, each of the colour and opacity of
// its genus (kSky), lit by the sun on their tops and sides and darker under.
// The clouds let through to the ground and the water what their map of
// shadows says (deep_cloud_shadow.frag): what the cells on the sun's ray
// through the point let through, if the point is under them, all if it is
// over them, between within them. Out of the map, or without it, the
// share that reaches the eye (`sunLight`) is all over.
//
// The terrain casts its shadows too: its depths as the sun sees them, in a
// near box and a far one around the eye (terrainShadow), tell what of the
// sun a point gets past the ground on its way. The point is looked up a
// texel and a half off its face and towards the sun, or the faces would
// shadow themselves; four lookups between texels soften the edges; and
// the near box gives way to the far one over its last tenth.
//
// What is far fades into the sky of its direction through the air
// (deep_air.glsl), unless the eye is under the water.
in vec3 rel;
in vec3 normal;
in vec3 up;
in float elevation;
flat in int contents;
uniform int mode;
uniform vec3 skyColor;
uniform float logFar;       // log2(1 + farthest distance)
uniform vec4 underwater;    // water colour, and σ (1/m) if the eye is in water, else 0
uniform vec3 waterColor;
uniform float waterSigma;   // 1/m
uniform sampler2D opaqueDepth;
uniform vec2 screenSize;
uniform vec3 materialColors[16];  // by terrain::DeepMaterial
uniform vec3 eyeGrain;  // the eye's place modulo 4096 m: where the grain of the cells is fixed
uniform float sunLight;  // share of the sun that the clouds let through to the eye
uniform sampler2D cloudShadow;  // what they let through, the lowest and the highest of them (shares of the ceiling)
uniform vec3 shadowCenter;      // the map's centre, from the eye (m)
uniform vec3 shadowU;           // its axes, over its width (1/m)
uniform vec3 shadowV;
uniform float shadowCeiling;    // m
uniform float shadowOn;         // 1 with a map, else 0
uniform sampler2DShadow terrainShadow;  // the near box's depths, then the far one's beside them
uniform mat4 terrainClip[2];    // from the eye when each was drawn to its clip space
uniform vec3 terrainShift[2];   // from that eye to the eye now (m)
uniform float terrainTexel[2];  // m
uniform float terrainOn;        // 1 with the map, else 0
uniform vec4 haze;       // colour of the cloud the eye is in, and its σ (1/m; 0 out of any)
out vec4 finalColor;

// The cells of the sky by their contents less 32: clouds of each genus
// (clouds::CloudGenus), then rain and snow; colour and opacity.
const vec4 kSky[18] = vec4[18](
    vec4(1.00, 1.00, 1.00, 0.00),  // (no genus)
    vec4(0.98, 0.98, 1.00, 0.35),  // cirrus
    vec4(0.97, 0.98, 1.00, 0.40),  // cirrocumulus
    vec4(0.96, 0.96, 0.99, 0.30),  // cirrostratus
    vec4(0.95, 0.96, 0.98, 0.80),  // altocumulus
    vec4(0.81, 0.83, 0.88, 0.75),  // altostratus
    vec4(0.63, 0.65, 0.70, 0.95),  // nimbostratus
    vec4(0.87, 0.88, 0.91, 0.88),  // stratocumulus
    vec4(0.78, 0.79, 0.82, 0.88),  // stratus
    vec4(0.99, 0.99, 0.99, 0.92),  // cumulus
    vec4(0.55, 0.57, 0.62, 0.95),  // cumulonimbus
    vec4(1.0), vec4(1.0), vec4(1.0), vec4(1.0), vec4(1.0),
    vec4(0.70, 0.75, 0.83, 0.12),  // rain
    vec4(0.93, 0.95, 0.97, 0.25)); // snow

/// The share of the sun that the clouds let through to a point (from the
/// eye) at this height over the sea.
float sun_through(vec3 at, float height) {
    if (shadowOn <= 0.0) return sunLight;
    vec3 q = at - shadowCenter;
    vec2 st = vec2(dot(q, shadowU), dot(q, shadowV)) + 0.5;
    vec2 edge = abs(st - 0.5);
    float inside = 1.0 - smoothstep(0.42, 0.5, max(edge.x, edge.y));
    if (inside <= 0.0) return sunLight;
    vec4 s = texture(cloudShadow, st);
    float lowest = s.g * shadowCeiling, highest = max(s.b * shadowCeiling, lowest + 1.0);
    float through = mix(s.r, 1.0, smoothstep(lowest, highest, height));
    return mix(sunLight, through, inside);
}

/// The share of the sun that the terrain leaves to a point (from the eye)
/// on a face of normal n, by box k; how far within the box it is (0 at the
/// middle, 0.5 at its sides, more out of it).
float terrain_box(int k, vec3 at, vec3 n, out float within) {
    float texel = terrainTexel[k];
    vec3 p = at + terrainShift[k] + (n + sunDir) * (1.5 * texel);
    vec3 s = (terrainClip[k] * vec4(p, 1.0)).xyz * 0.5 + 0.5;
    vec2 edge = abs(s.xy - 0.5);
    within = max(edge.x, edge.y);
    if (within >= 0.49 || s.z >= 1.0) return 1.0;
    vec2 t = vec2(0.5 / float(textureSize(terrainShadow, 0).x), 0.5 / float(textureSize(terrainShadow, 0).y));
    float x = (float(k) + s.x) * 0.5;  // the boxes side by side
    float lit = texture(terrainShadow, vec3(x - t.x, s.y - t.y, s.z)) + texture(terrainShadow, vec3(x + t.x, s.y - t.y, s.z)) +
                texture(terrainShadow, vec3(x - t.x, s.y + t.y, s.z)) + texture(terrainShadow, vec3(x + t.x, s.y + t.y, s.z));
    return 0.25 * lit;
}

/// The share of the sun that the terrain leaves to a point (from the eye)
/// on a face of normal n.
float terrain_lit(vec3 at, vec3 n) {
    if (terrainOn <= 0.0) return 1.0;
    float near_within, far_within;
    float near = terrain_box(0, at, n, near_within);
    if (near_within < 0.44) return near;
    float far = terrain_box(1, at, n, far_within);
    if (far_within >= 0.49) return 1.0;
    return mix(near, far, smoothstep(0.44, 0.49, near_within));
}

float hash(vec3 p) { return fract(sin(dot(p, vec3(12.9898, 78.233, 37.719))) * 43758.5453); }

void main() {
    float dist = length(rel);
    float depth = log2(1.0 + dist) / logFar;
    gl_FragDepth = depth;
    vec3 n = normalize(normal);
    vec3 view = rel / max(dist, 1e-6);
    // Day from the sun 6° under the horizon to 2° over it (deep_daylight());
    // its own light while it is over it.
    float day = smoothstep(-0.105, 0.035, dot(up, sunDir));
    float risen = smoothstep(-0.01, 0.02, dot(up, sunDir));
    float direct = max(dot(n, sunDir), 0.0) * risen;  // over the clouds
    float lit = mode <= 1 ? sun_through(rel, elevation) * (direct > 0.0 || mode == 1 ? terrain_lit(rel, n) : 1.0)
                          : sunLight;
    float sun = direct * lit;                       // under them
    float sky = 0.25 + 0.2 * day;  // light of the sky
    vec3 color;
    float alpha = 1.0;
    if (mode >= 2) {
        vec4 look = kSky[clamp(contents - 32, 0, 17)];
        if (contents >= 48) {
            color = look.rgb * (0.3 + 0.55 * day);  // rain and snow: lit by the sky
        } else {
            float under = dot(n, up) < -0.5 ? 0.82 : 1.0;
            color = min(look.rgb * (0.5 + 0.3 * day + 0.5 * direct) * under, vec3(1.0));
        }
        alpha = mode == 3 ? min(1.0, 3.0 * look.a) : look.a;  // the streaks of what falls are thin
    } else if (mode == 0) {
        float flatness = dot(n, up);
        float grain = 0.9 + 0.2 * hash(floor(eyeGrain + rel - 0.01 * normal) + vec3(contents));
        // The colour of the material (terrain::DeepMaterial); the sides of a
        // layer of plants show the soil they grow in.
        int m = clamp(contents, 0, 15);
        vec3 base = materialColors[m];
        bool plants = m >= 5 && m <= 10;
        if (flatness < 0.7 && plants) base = mix(materialColors[3], base, 0.35);
        if (flatness < -0.7) base *= 0.6;  // overhangs
        color = base * grain * (sky + 0.8 * sun);
    } else {
        float behind = texture(opaqueDepth, gl_FragCoord.xy / screenSize).r;
        if (depth > behind) discard;
        float far = exp2(behind * logFar) - 1.0;
        float path = max(far - dist, 0.0);
        vec3 facing = gl_FrontFacing ? n : -n;
        float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(-view, facing), 0.0), 5.0);
        vec3 deep = waterColor * (sky + 0.6 * day * (0.4 + 0.6 * lit));
        if (underwater.w > 0.0) {
            // From under the water: its top, lit from over it.
            color = mix(deep, skyColor, 0.5);
            alpha = 0.5;
        } else {
            alpha = 1.0 - exp(-waterSigma * path);
            vec3 glint = vec3(pow(max(dot(reflect(view, facing), sunDir), 0.0), 200.0)) * day * lit * 4.0;
            color = mix(deep, skyColor, fresnel) + glint;
            alpha = clamp(max(alpha, fresnel) + glint.r, 0.0, 1.0);
        }
    }
    if (underwater.w > 0.0) {
        float through = exp(-underwater.w * dist);
        color = mix(underwater.rgb, color, through);
        if (mode == 1) alpha = mix(1.0, alpha, through);
    } else {
        color = through_air(color, view, dist, elevation);
    }
    if (haze.w > 0.0) {
        float through = exp(-haze.w * dist);
        color = mix(haze.rgb, color, through);
        if (mode != 0) alpha = mix(1.0, alpha, through);
    }
    finalColor = vec4(color, alpha);
}
