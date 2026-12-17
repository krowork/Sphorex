// The air of the deep planet, for its programs that draw what is seen
// through it (deep.frag, deep_rays.frag, deep_background.frag): the colour of
// the sky towards a direction, and what is left of a colour seen far away.
//
// sky(dir) goes from the colour at the zenith to that at the horizon, with
// the red glow of the setting sun near the horizon towards it
// (deep_sky_colors()); under the horizon of the sea's ball (as seen from the
// eye's height) it is the horizon's.
//
// through_air() is as light.glsl's: the air thins out exponentially with
// the height over the sea (airScale), and takes the light of what is far
// and gives that of the sky behind it instead, the blue first, so that what
// is far fades into the sky of its direction: blue by day, red towards the
// setting sun. A peak is clearer than a valley as far, and from high up all
// is clearer than from the ground.
uniform vec3 sunDir;
uniform vec3 eyeUp;
uniform float horizon;   // sine of the horizon's height (under 0 over the sea)
uniform vec3 zenithColor;
uniform vec3 horizonColor;
uniform vec3 glowColor;
uniform float eyeHeight;  // over the sea (m)
uniform float airSigma;   // the air's extinction at the sea's level (1/m), mean of the colours
uniform float airScale;   // it is e times thinner this much higher (m)
uniform float airRadius;  // the sea's (m)
const vec3 AIR_COLORS = vec3(0.75, 0.95, 1.30);  // extinction of each over the mean

vec3 sky(vec3 dir) {
    float height = max(dot(dir, eyeUp) - horizon, 0.0);
    float towards = 0.5 + 0.5 * dot(dir, sunDir);
    return mix(zenithColor, horizonColor, exp(-4.5 * height)) + glowColor * exp(-5.0 * height) * pow(towards, 6.0);
}

/// The height over the sea of the point `dist` away from the eye towards
/// `dir`, on the curved planet.
float height_along(vec3 dir, float dist) {
    return eyeHeight + dist * dot(dir, eyeUp) + dist * dist / (2.0 * airRadius);
}

/// What is left of `color`, at `height` over the sea, `dist` away from the
/// eye towards `dir`, with the sky's colour there in place of what the air
/// takes.
vec3 through_air(vec3 color, vec3 dir, float dist, float height) {
    float h0 = eyeHeight / airScale, h1 = height / airScale;
    float rise = h1 - h0;
    float density = abs(rise) < 1.0e-3 ? exp(-h0) : (exp(-h0) - exp(-h1)) / rise;
    return mix(sky(dir), color, exp(-airSigma * density * dist * AIR_COLORS));
}
