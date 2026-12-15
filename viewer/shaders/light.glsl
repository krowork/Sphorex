// The lights and the air, for all the programs: light(position, normal, lit) is what a face
// there gets, where `lit` is the share of the star that nothing hides from it;
// sky(dir), the colour of the sky towards there; and through_air(color,
// position), what is left of a colour seen from afar (as Atmosphere::depth()).
// The air takes the light of the faces and gives that of the sky behind them
// instead, the blue first, so that what is far fades into it.
uniform vec3 viewPos;
uniform vec3 sunDir;
uniform int lightMode;
uniform float fluxScale;
const float PI = 3.14159265358979;
const vec3 NIGHT = vec3(0.13, 0.14, 0.20);
const vec3 STARLIGHT = vec3(1.0, 0.97, 0.90);
uniform float air;  // from 0 = none to 1
uniform vec3 skyZenith;
uniform vec3 skyHorizon;
uniform vec3 skyGlow;
uniform float skylightStrength;
uniform float horizonDip;  // see Atmosphere::horizon_dip()
uniform vec3 airShell;  // floor, thickness, extinction: see Atmosphere
const vec3 AIR_COLORS = vec3(0.75, 0.95, 1.30);  // extinction of each over the mean (the least: kLeastAirColor)
uniform vec4 moonBall;   // centre and radius of the moon (radius 0 = none)
uniform float starAngle; // angular radius of the star's disc
// As sphorex::star::disc_seen(): the share of a disc of angular radius
// `light` that a disc of radius `blocker`, `d` from its centre, leaves seen.
float disc_seen(float light, float blocker, float d) {
    if (blocker <= 0.0 || d >= light + blocker) return 1.0;
    if (d <= blocker - light) return 0.0;
    float a2 = light * light, b2 = blocker * blocker;
    if (d <= light - blocker) return 1.0 - b2 / a2;
    float ca = clamp((d * d + a2 - b2) / (2.0 * d * light), -1.0, 1.0);
    float cb = clamp((d * d + b2 - a2) / (2.0 * d * blocker), -1.0, 1.0);
    float k = (-d + light + blocker) * (d + light - blocker) * (d - light + blocker) * (d + light + blocker);
    float covered = a2 * acos(ca) + b2 * acos(cb) - 0.5 * sqrt(max(k, 0.0));
    return clamp(1.0 - covered / (PI * a2), 0.0, 1.0);
}
float angle_between(vec3 a, vec3 b) { return atan(length(cross(a, b)), dot(a, b)); }
// Share of the star that the moon leaves seen from a point: its shadow.
float past_moon(vec3 position) {
    if (moonBall.w <= 0.0) return 1.0;
    vec3 to_moon = moonBall.xyz - position;
    vec3 l = normalize(sunDir);
    if (dot(to_moon, l) <= 0.0) return 1.0;
    float far = length(to_moon);
    return disc_seen(starAngle, asin(min(moonBall.w / far, 1.0)), angle_between(to_moon / far, l));
}
vec3 sky(vec3 dir) {
    float height = max(dot(dir, normalize(viewPos)) + horizonDip, 0.0);
    float towards = 0.5 + 0.5 * dot(dir, normalize(sunDir));
    return mix(skyZenith, skyHorizon, exp(-4.5 * height)) + skyGlow * exp(-5.0 * height) * pow(towards, 6.0);
}
vec3 through_air(vec3 color, vec3 position) {
    if (air <= 0.0) return color;
    vec3 way = position - viewPos;
    float far = length(way);
    float h0 = (length(viewPos) - airShell.x) / airShell.y, h1 = (length(position) - airShell.x) / airShell.y;
    float rise = h1 - h0;
    float density = abs(rise) < 1.0e-3 ? exp(-h0) : (exp(-h0) - exp(-h1)) / rise;
    return mix(sky(way / max(far, 1.0e-9)), color, exp(-air * airShell.z * density * far * AIR_COLORS));
}
vec3 light(vec3 position, vec3 n, float lit) {
    if (lightMode == 2) {
        vec3 up = normalize(position);
        float sin_phi = up.z;
        float cos_phi = sqrt(max(0.0, 1.0 - sin_phi * sin_phi));
        float sin_d = clamp(normalize(sunDir).z, -1.0, 1.0);
        float cos_d = sqrt(max(0.0, 1.0 - sin_d * sin_d));
        // Half-length of the day h0, with cos h0 = -tan(phi) tan(delta).
        float x = -sin_phi * sin_d;
        float y = cos_phi * cos_d;
        float h0 = x <= -y ? PI : (x >= y ? 0.0 : acos(clamp(x / y, -1.0, 1.0)));
        // Relative to the equator at an equinox at the mean distance (= 1).
        float q = max(0.0, fluxScale * (h0 * sin_phi * sin_d + y * sin(h0)));
        float relief = 0.8 + 0.2 * max(dot(n, up), 0.0);
        return NIGHT + STARLIGHT * (0.9 * q) * relief;  // linear: seasons stay visible
    }
    if (lightMode == 1) {
        vec3 l = normalize(sunDir);
        float day = smoothstep(-0.04, 0.04, dot(normalize(position), l));
        float diffuse = max(dot(n, l), 0.0);
        // What the star does not reach gets the light of the sky: from orbit a
        // constant; through the air, its colour, more the more of it the face looks at.
        vec3 skylight = 0.15 * skylightStrength * (skyZenith + skyHorizon) * (0.7 + 0.3 * dot(n, normalize(position)));
        day *= past_moon(position);  // in the moon's shadow, an eclipse
        return NIGHT + mix(STARLIGHT * 0.12 * day, skylight, air) + STARLIGHT * (0.88 * diffuse * lit * day);
    }
    return vec3(0.28 + 0.72 * abs(dot(n, normalize(viewPos - position))));
}
