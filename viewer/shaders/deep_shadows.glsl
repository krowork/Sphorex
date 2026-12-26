// The shadows of the deep planet, for its programs that light by the sun
// (deep.frag, deep_rays.frag): what of it the clouds and the terrain leave
// to a point. With deep_air.glsl before it, for sunDir.
//
// The clouds let through to a point what their map of shadows says
// (deep_cloud_shadow.frag): what the faces of their blocks on the sun's ray
// through the point let through, if the point is under them, all if it is
// over them, between within them. Out of the map, or without it, the share that
// reaches the eye (`sunLight`) is all over. What they let through is taken
// as the mean of a disc of lookups between texels, as wide as the penumbra
// of the clouds over the point (the higher they are, the wider), so that
// their shadows have soft, round edges and not the square ones of their
// blocks; the lowest and the highest of them, from the one texel the point
// is over, as they cannot be blended.
//
// The terrain casts its shadows too: its depths as the sun sees them, in a
// near box and a far one around the eye, or what it watches from afar
// (terrainShadow), tell what of the sun a point gets past the ground on its way. A point of a face is looked
// up a texel and a half off it and towards the sun, or the faces would
// shadow themselves; four lookups between texels soften the edges; and
// the near box gives way to the far one over its last tenth.
uniform float sunLight;  // share of the sun that the clouds let through to the eye
uniform sampler2D cloudShadow;  // what they let through, one less the lowest and the highest of them (shares of the ceiling)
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

// The penumbra of the clouds' shadows widens by kCloudSpread of the height
// from the point up to them (the sun's width, and the clouds' frayed
// edges), between kCloudPenumbraMin and kCloudPenumbraMax texels (some 40 m).
const float kCloudSpread = 0.012;
const float kCloudPenumbraMin = 1.0;
const float kCloudPenumbraMax = 3.0;

/// The map of the clouds' shadows at st, for a point at this height: what
/// they let through as the mean of a disc around it, as wide as the
/// penumbra of the lowest of them near; the lowest and the highest as at
/// its texel. A ring of lookups as wide as the widest penumbra tells how
/// low they are near, and where it and the middle all let through as much,
/// as away from the edges of the shadows, the disc is not looked up: a
/// point takes some 8 lookups away from the edges and 16 near them, rather
/// than 26 everywhere with a disc of seventeen (over a desert under cumulus,
/// 7.6 to 8.5 ms a frame of the GPU's rather than 8.7 to 9.4).
vec4 cloud_shadow_soft(vec2 st, float height) {
    vec2 size = vec2(textureSize(cloudShadow, 0));
    vec4 s = texelFetch(cloudShadow, clamp(ivec2(st * size), ivec2(0), ivec2(size) - 1), 0);
    float middle = texture(cloudShadow, st).r;
    vec2 widest = kCloudPenumbraMax / size;
    float near = s.g, least = middle, most = middle;
    for (int i = 0; i < 6; ++i) {
        float a = float(i) * 1.0471976;
        vec2 ring = texture(cloudShadow, st + widest * vec2(cos(a), sin(a))).rg;
        near = max(near, ring.y);
        least = min(least, ring.x);
        most = max(most, ring.x);
    }
    if (most - least < 0.01) {
        s.r = middle;
        return s;
    }
    float texelM = 1.0 / (length(shadowU) * size.x);
    float above = max((1.0 - near) * shadowCeiling - height, 0.0);
    vec2 r = clamp(above * kCloudSpread / texelM, kCloudPenumbraMin, kCloudPenumbraMax) / size;
    // The disc: its middle and a ring of 8 at 0.7 of it, each lookup
    // between texels a texel wide itself.
    float through = middle;
    for (int i = 0; i < 8; ++i) {
        float a = (float(i) + 0.5) * 0.7853982;
        through += texture(cloudShadow, st + 0.7 * r * vec2(cos(a), sin(a))).r;
    }
    s.r = through / 9.0;
    return s;
}

/// The share of the sun that the clouds let through to a point (from the
/// eye) at this height over the sea; `outside` out of their map.
float sun_through(vec3 at, float height, float outside) {
    if (shadowOn <= 0.0) return outside;
    vec3 q = at - shadowCenter;
    vec2 st = vec2(dot(q, shadowU), dot(q, shadowV)) + 0.5;
    vec2 edge = abs(st - 0.5);
    float inside = 1.0 - smoothstep(0.42, 0.5, max(edge.x, edge.y));
    if (inside <= 0.0) return outside;
    vec4 s = cloud_shadow_soft(st, height);
    float lowest = (1.0 - s.g) * shadowCeiling, highest = max(s.b * shadowCeiling, lowest + 1.0);
    float through = mix(s.r, 1.0, smoothstep(lowest, highest, height));
    return mix(outside, through, inside);
}

/// As sun_through() with all out of the map, and whether the point is
/// within the clouds of the map besides (`cloud`): between the lowest and
/// the highest of those on its ray of the sun, where they take some of it.
/// One lookup for both.
float sun_in_air(vec3 at, float height, out bool cloud) {
    cloud = false;
    if (shadowOn <= 0.0) return 1.0;
    vec3 q = at - shadowCenter;
    vec2 st = vec2(dot(q, shadowU), dot(q, shadowV)) + 0.5;
    if (any(lessThan(st, vec2(0.0))) || any(greaterThan(st, vec2(1.0)))) return 1.0;
    vec2 size = vec2(textureSize(cloudShadow, 0));
    vec4 s = texelFetch(cloudShadow, clamp(ivec2(st * size), ivec2(0), ivec2(size) - 1), 0);
    float lowest = (1.0 - s.g) * shadowCeiling;
    cloud = s.r < 0.9 && height >= lowest && height <= s.b * shadowCeiling;
    vec2 edge = abs(st - 0.5);
    float inside = 1.0 - smoothstep(0.42, 0.5, max(edge.x, edge.y));
    if (inside <= 0.0) return 1.0;
    float highest = max(s.b * shadowCeiling, lowest + 1.0);
    float through = mix(s.r, 1.0, smoothstep(lowest, highest, height));
    return mix(1.0, through, inside);
}

/// The share of the sun that the terrain leaves to a point (from the eye)
/// on a face of normal n (none: in the air), by box k, in four lookups or
/// in one; how far within the box it is (0 at the middle, 0.5 at its
/// sides, more out of it).
float terrain_box(int k, vec3 at, vec3 n, bool soft, out float within) {
    float texel = terrainTexel[k];
    vec3 p = at + terrainShift[k] + (n + sunDir) * (1.5 * texel);
    vec3 s = (terrainClip[k] * vec4(p, 1.0)).xyz * 0.5 + 0.5;
    vec2 edge = abs(s.xy - 0.5);
    within = max(edge.x, edge.y);
    if (within >= 0.49 || s.z >= 1.0) return 1.0;
    float x = (float(k) + s.x) * 0.5;  // the boxes side by side
    if (!soft) return texture(terrainShadow, vec3(x, s.y, s.z));
    vec2 t = vec2(0.5 / float(textureSize(terrainShadow, 0).x), 0.5 / float(textureSize(terrainShadow, 0).y));
    float lit = texture(terrainShadow, vec3(x - t.x, s.y - t.y, s.z)) + texture(terrainShadow, vec3(x + t.x, s.y - t.y, s.z)) +
                texture(terrainShadow, vec3(x - t.x, s.y + t.y, s.z)) + texture(terrainShadow, vec3(x + t.x, s.y + t.y, s.z));
    return 0.25 * lit;
}

/// The share of the sun that the terrain leaves to a point (from the eye)
/// on a face of normal n (none: in the air), its edges soft or not.
float terrain_lit(vec3 at, vec3 n, bool soft) {
    if (terrainOn <= 0.0) return 1.0;
    float near_within, far_within;
    float near = terrain_box(0, at, n, soft, near_within);
    if (near_within < 0.44) return near;
    float far = terrain_box(1, at, n, soft, far_within);
    if (far_within >= 0.49) return 1.0;
    return mix(near, far, smoothstep(0.44, 0.49, near_within));
}

