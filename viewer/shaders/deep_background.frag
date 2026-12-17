#version 330
// What is behind all else on the deep planet, where nothing was drawn: the
// sky of the air, the far stars and the sun, before the water and the
// clouds are drawn over them (deep_sky.frag), so that the clouds hide them
// as they hide the ground.
//
// The sky goes from its colour at the zenith to that at the horizon, which
// is also that of the fog the far ground fades into, with the red glow of
// the setting sun near the horizon towards it (deep_sky_colors()). Under
// the horizon of the sea's ball (as seen from the eye's height) it is the
// horizon's colour, and no stars nor sun: there the planet is, though the
// chunks drawn may not reach it.
//
// The stars are those of the map (assets/starmap.jpg), as the planet's
// axes are among them at the time; the light of the sky hides them, as in
// sky.frag: by day none, at dusk the brightest.
//
// The sun's disc is the star's as seen from the planet, though never less
// than a pixel and a half across, its edge smoothed over a pixel; around it
// a glow, as the eye sees around a bright light. The lower the sun, the
// redder and dimmer. The disc hides the sky and the stars behind it; the
// glow is added to them.
in vec2 uv;
uniform sampler2D opaqueDepth;
uniform sampler2D starMap;
uniform vec3 camRight;
uniform vec3 camUp;
uniform vec3 camAhead;
uniform float tanHalf;   // of half the window's height's angle
uniform float aspect;
uniform float pixel;     // the angle of a pixel (rad)
uniform vec3 sunDir;
uniform float sunAngle;  // angular radius of its disc (rad)
uniform vec3 eyeUp;
uniform float horizon;   // sine of the horizon's height (under 0 over the sea)
uniform vec3 zenithColor;
uniform vec3 horizonColor;
uniform vec3 glowColor;
uniform float stars;      // brightness of the map, 0 = none
uniform vec3 starAxes[3];  // the planet's axes among the stars
out vec4 finalColor;

const float TAU = 6.28318530718;

// As sky.frag's.
vec3 starlight(vec3 dir) {
    vec3 d = dir.x * starAxes[0] + dir.y * starAxes[1] + dir.z * starAxes[2];
    float u = 0.5 - atan(d.y, d.x) / TAU;  // the map's right ascension grows to the left
    float v = 0.5 - asin(clamp(d.z, -1.0, 1.0)) / (0.5 * TAU);
    // Across the seam u jumps by 1: of two readings of it, the one that does
    // not jump here sets the detail, else a line of the blurriest one shows.
    float u2 = fract(u + 0.5) - 0.5;
    if (fwidth(u2) < fwidth(u) - 1.0e-6) u = u2;
    return texture(starMap, vec2(u, v)).rgb;
}

void main() {
    if (texture(opaqueDepth, uv).r < 1.0) discard;  // the ground is there
    vec3 dir = normalize(camAhead + (uv.x * 2.0 - 1.0) * tanHalf * aspect * camRight + (uv.y * 2.0 - 1.0) * tanHalf * camUp);

    float over = dot(dir, eyeUp) - horizon;  // over the horizon, as a difference of sines
    float height = max(over, 0.0);
    float towards = 0.5 + 0.5 * dot(dir, sunDir);
    vec3 color = mix(zenithColor, horizonColor, exp(-4.5 * height)) +
                 glowColor * exp(-5.0 * height) * pow(towards, 6.0);
    if (over > 0.0) {
        if (stars > 0.0) color += stars * starlight(dir) * exp(-30.0 * dot(color, vec3(0.30, 0.59, 0.11)));

        float sun_height = dot(sunDir, eyeUp) - horizon;
        float radius = max(sunAngle, 0.75 * pixel);
        // Its share over the horizon, and its colour: the air reddens it when low.
        float risen = smoothstep(-radius, radius, sun_height);
        if (risen > 0.0) {
            float low = exp(-max(sun_height, 0.0) / 0.08);
            vec3 sun = mix(vec3(1.0), vec3(1.0, 0.55, 0.25), low);
            float angle = atan(length(cross(dir, sunDir)), dot(dir, sunDir));
            float disc = (1.0 - smoothstep(radius - 0.5 * pixel, radius + 0.5 * pixel, angle)) * risen;
            float glow = 0.55 * exp(-angle / (3.0 * radius + 2.0 * pixel)) + 0.18 * exp(-angle / 0.12);
            glow *= (1.0 - 0.5 * low) * risen;
            color = mix(color + sun * glow, sun, disc);
        }
    }
    // A little noise, less than a step of the colours: else the dark sky would show bands.
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
    finalColor = vec4(color + noise / 255.0, 1.0);
}
