#version 330
// Opaque faces (mode 0) and water (mode 1) of the deep planet.
//
// Depth: the distance from the eye on a logarithmic scale, so that a depth
// buffer of 24 bits keeps a part in a million from 5 cm to 10^8 m.
//
// Water is drawn after the rest, from both sides, blended. It is tested by
// hand against the depths of what was drawn (opaqueDepth), and lets through
// what is behind it as light through water does (Beer-Lambert): exp(-σ·d)
// over the way d from its face to what is behind it. Seen from under it, the
// eye's own water dims everything by the way to it (underwater).
in vec3 rel;
in vec3 normal;
in vec3 up;
in float elevation;
flat in int contents;
uniform int mode;
uniform vec3 sunDir;
uniform vec3 skyColor;
uniform float fogDistance;  // of the air (m)
uniform float logFar;       // log2(1 + farthest distance)
uniform vec4 underwater;    // water colour, and σ (1/m) if the eye is in water, else 0
uniform vec3 waterColor;
uniform float waterSigma;   // 1/m
uniform sampler2D opaqueDepth;
uniform vec2 screenSize;
uniform vec3 materialColors[16];  // by terrain::DeepMaterial
uniform vec3 eyeGrain;  // the eye's place modulo 4096 m: where the grain of the cells is fixed
out vec4 finalColor;

float hash(vec3 p) { return fract(sin(dot(p, vec3(12.9898, 78.233, 37.719))) * 43758.5453); }

void main() {
    float dist = length(rel);
    float depth = log2(1.0 + dist) / logFar;
    gl_FragDepth = depth;
    vec3 n = normalize(normal);
    vec3 view = rel / max(dist, 1e-6);
    float day = smoothstep(-0.1, 0.15, dot(up, sunDir));
    float sun = max(dot(n, sunDir), 0.0) * day;
    float sky = 0.25 + 0.2 * day;  // light of the sky
    vec3 color;
    float alpha = 1.0;
    if (mode == 0) {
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
        vec3 deep = waterColor * (sky + 0.6 * day);
        if (underwater.w > 0.0) {
            // From under the water: its top, lit from over it.
            color = mix(deep, skyColor, 0.5);
            alpha = 0.5;
        } else {
            alpha = 1.0 - exp(-waterSigma * path);
            vec3 glint = vec3(pow(max(dot(reflect(view, facing), sunDir), 0.0), 200.0)) * day * 4.0;
            color = mix(deep, skyColor, fresnel) + glint;
            alpha = clamp(max(alpha, fresnel) + glint.r, 0.0, 1.0);
        }
    }
    if (underwater.w > 0.0) {
        float through = exp(-underwater.w * dist);
        color = mix(underwater.rgb, color, through);
        if (mode == 1) alpha = mix(1.0, alpha, through);
    } else {
        color = mix(skyColor, color, exp(-dist / fogDistance));
    }
    finalColor = vec4(color, alpha);
}
