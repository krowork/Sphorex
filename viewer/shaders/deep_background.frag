// What is behind all else on the deep planet, where nothing was drawn: the
// sky of the air, the far stars and the sun, before the water and the
// clouds are drawn over them (deep.frag), so that the clouds hide them
// as they hide the ground.
//
// The sky is deep_air.glsl's sky(), which the far ground fades into. Under
// the horizon of the sea's ball (as seen from the eye's height) there are
// no stars nor sun: there the planet is, though the chunks drawn may not
// reach it.
//
// The stars are those of the map (assets/starmap.jpg), as the planet's
// axes are among them at the time; the light of the sky hides them, as in
// sky.frag: by day none, at dusk the brightest.
//
// The moon is the planet's (star::Moon), where it is in the sky from the
// eye, as large as it is from there, its edge smoothed over a pixel: where
// the ray of each pixel meets its ball, lit from the star as in moon.frag
// (its dust, its markings fixed to it, the planet's shine on its night side
// and the planet's shadow, which leaves it red in an eclipse). The air's sky
// is over it, so by day it is pale; it hides the stars and the sun behind it.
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
uniform float sunAngle;  // angular radius of its disc (rad)
uniform float stars;      // brightness of the map, 0 = none
uniform vec3 starAxes[3];  // the planet's axes among the stars
uniform vec4 moonDir;      // from the eye, unit, and the sine of its angular radius (0: none)
uniform vec4 moonAt;       // its centre from the planet's, and its radius, in planet radii
uniform vec3 moonAxes[3];  // its own axes
uniform float moonAlbedo;
uniform vec3 sunColor;     // high
uniform vec3 lowSunColor;  // near the horizon
out vec4 finalColor;

const float TAU = 6.28318530718;
const float HALF_TAU = 3.14159265359;
const float PLANET_ALBEDO = 0.3;
const vec3 MOON_BENT_LIGHT = vec3(0.012, 0.0035, 0.001);  // of the starlight, red: the planet's sunsets

float angle_of(vec3 a, vec3 b) { return atan(length(cross(a, b)), dot(a, b)); }

// As light.glsl's disc_seen(): the share of a disc of angular radius `light`
// that a disc of radius `blocker`, `d` from its centre, leaves seen.
float seen_past(float light, float blocker, float d) {
    if (blocker <= 0.0 || d >= light + blocker) return 1.0;
    if (d <= blocker - light) return 0.0;
    float a2 = light * light, b2 = blocker * blocker;
    if (d <= light - blocker) return 1.0 - b2 / a2;
    float ca = clamp((d * d + a2 - b2) / (2.0 * d * light), -1.0, 1.0);
    float cb = clamp((d * d + b2 - a2) / (2.0 * d * blocker), -1.0, 1.0);
    float k = (-d + light + blocker) * (d + light - blocker) * (d - light + blocker) * (d + light + blocker);
    float covered = a2 * acos(ca) + b2 * acos(cb) - 0.5 * sqrt(max(k, 0.0));
    return clamp(1.0 - covered / (HALF_TAU * a2), 0.0, 1.0);
}

// As moon.frag's: its markings, and what its dust sends towards v, lit from l.
float moon_hash(vec3 p) {
    p = fract(p * 0.3183099 + 0.1);
    p *= 17.0;
    return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}
float moon_noise(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(moon_hash(i), moon_hash(i + vec3(1, 0, 0)), f.x),
                   mix(moon_hash(i + vec3(0, 1, 0)), moon_hash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(moon_hash(i + vec3(0, 0, 1)), moon_hash(i + vec3(1, 0, 1)), f.x),
                   mix(moon_hash(i + vec3(0, 1, 1)), moon_hash(i + vec3(1, 1, 1)), f.x), f.y),
               f.z);
}
float markings(vec3 n) {
    float f = 0.55 * moon_noise(2.2 * n + 3.1) + 0.3 * moon_noise(5.3 * n) + 0.15 * moon_noise(13.0 * n);
    return mix(0.62, 1.18, smoothstep(0.38, 0.62, f));
}
float dust(vec3 n, vec3 l, vec3 v) {
    float mu0 = dot(n, l), mu = max(dot(n, v), 0.0);
    return mu0 > 0.0 ? 2.0 * mu0 / (mu0 + mu + 1.0e-6) : 0.0;
}

// The moon along `dir`: its colour, and how much of the pixel it covers.
vec4 moon(vec3 dir) {
    if (moonDir.w <= 0.0) return vec4(0.0);
    vec3 c = moonDir.xyz;  // its centre, at a distance of 1
    float r = moonDir.w;
    float off = angle_of(dir, c) - asin(min(r, 1.0));
    float coverage = clamp(0.5 - off / pixel, 0.0, 1.0);
    if (coverage <= 0.0) return vec4(0.0);
    // Where the ray meets the ball (at its edge, the nearest point of it).
    float along = dot(c, dir);
    float t = along - sqrt(max(r * r - (1.0 - along * along), 0.0));
    vec3 n = normalize(t * dir - c);
    vec3 l = sunDir;
    float albedo = moonAlbedo * markings(vec3(dot(n, moonAxes[0]), dot(n, moonAxes[1]), dot(n, moonAxes[2])));
    // The point in planet radii: how much of the star the planet hides from it.
    vec3 q = moonAt.xyz + n * moonAt.w;
    float d = length(q);
    vec3 to_planet = -q / d;
    float lit = seen_past(sunAngle, asin(min(1.0 / d, 1.0)), angle_of(to_planet, l));
    // The planet's light: its lit share seen from there, as a Lambert ball's.
    float phase_angle = angle_of(l, -to_planet);
    float planet_phase = (sin(phase_angle) + (HALF_TAU - phase_angle) * cos(phase_angle)) / HALF_TAU;
    float shine = (2.0 / 3.0) * PLANET_ALBEDO * planet_phase / (d * d);
    float from_star = dust(n, l, -dir);
    vec3 light = from_star * lit + dust(n, to_planet, -dir) * shine + MOON_BENT_LIGHT * from_star * (1.0 - lit);
    return vec4(pow(albedo * light, vec3(1.0 / 2.2)), coverage);
}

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
    vec3 color = sky(dir);
    if (over > 0.0) {
        // The moon hides the stars behind it; the air's sky is over it.
        vec4 m = moon(dir);
        if (stars > 0.0) color += (1.0 - m.a) * stars * starlight(dir) * exp(-30.0 * dot(color, vec3(0.30, 0.59, 0.11)));
        color += m.a * m.rgb;

        float sun_height = dot(sunDir, eyeUp) - horizon;
        float radius = max(sunAngle, 0.75 * pixel);
        // Its share over the horizon, and its colour: the air reddens it when low.
        float risen = smoothstep(-radius, radius, sun_height);
        if (risen > 0.0) {
            float low = exp(-max(sun_height, 0.0) / 0.08);
            vec3 sun = mix(sunColor, lowSunColor, low);
            float angle = atan(length(cross(dir, sunDir)), dot(dir, sunDir));
            float disc = (1.0 - smoothstep(radius - 0.5 * pixel, radius + 0.5 * pixel, angle)) * risen * (1.0 - m.a);
            float glow = 0.55 * exp(-angle / (3.0 * radius + 2.0 * pixel)) + 0.18 * exp(-angle / 0.12);
            glow *= (1.0 - 0.5 * low) * risen;
            color = mix(color + sun * glow, sun, disc);
        }
    }
    // A little noise, less than a step of the colours: else the dark sky would show bands.
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
    finalColor = vec4(color + noise / 255.0, 1.0);
}
