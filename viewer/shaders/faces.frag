in vec3 fragPosition;
in vec3 fragNormal;
in vec4 fragColor;
out vec4 finalColor;
uniform float shadows;  // from 0 = none to 1
uniform sampler2DShadow shadowMap;  // a box beside the other
uniform sampler2D cloudMap;         // what the clouds let through, the same
uniform mat4 shadowClips[SHADOW_BOXES];
uniform float shadowTexels[SHADOW_BOXES];

// Share of the star seen from a point, by the finest box that it is in.
float star_seen(vec3 position, vec3 n) {
    vec2 texel = 1.0 / vec2(textureSize(shadowMap, 0));
    vec2 cloud_texel = 1.0 / vec2(textureSize(cloudMap, 0));
    float margin = 1.0 - 8.0 * texel.y;
    for (int i = 0; i < SHADOW_BOXES; ++i) {
        // From a little over the face, so that it casts none on itself.
        vec3 at = (shadowClips[i] * vec4(position + 2.5 * shadowTexels[i] * n, 1.0)).xyz;
        // Past its far side it lacks some of what casts on the point.
        if (max(abs(at.x), abs(at.y)) > margin || at.z > 1.0) continue;
        at = 0.5 * at + 0.5;
        at.x = (at.x + float(i)) / float(SHADOW_BOXES);
        float seen = 0.0;
        for (int x = -1; x <= 1; ++x) {
            for (int y = -1; y <= 1; ++y) {
                vec2 around = vec2(x, y);
                seen += textureLod(shadowMap, vec3(at.xy + around * texel, at.z), 0.0) *
                        textureLod(cloudMap, at.xy + around * cloud_texel, 0.0).r;
            }
        }
        return seen / 9.0;
    }
    return 1.0;
}

void main() {
    vec3 n = normalize(fragNormal);
    float lit = shadows > 0.0 && lightMode == 1 && dot(n, sunDir) > 0.0 ? mix(1.0, star_seen(fragPosition, n), shadows) : 1.0;
    finalColor = vec4(through_air(fragColor.rgb * light(fragPosition, n, lit), fragPosition), fragColor.a);
}
